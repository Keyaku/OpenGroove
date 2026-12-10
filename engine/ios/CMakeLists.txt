# The engine as the iOS app's executable (build.sh drives this with toolchain.cmake).
#   -DSDL3_SRC=<SDL3 source tree>
cmake_minimum_required(VERSION 3.16)
project(bust_ios C OBJC)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(ENGINE ${CMAKE_CURRENT_SOURCE_DIR}/..)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
# BUST_IOS_VULKAN: the Vulkan renderer, through MoltenVK (-DMOLTENVK=<its release's tree>: the Vulkan headers; build.sh puts
# its framework into the bundle). SDL then loads a Vulkan library, the engine's back end is built in (BUST_VULKAN).
option(BUST_IOS_VULKAN "the Vulkan renderer, through MoltenVK" OFF)
set(SDL_VULKAN ${BUST_IOS_VULKAN} CACHE BOOL "" FORCE)
add_subdirectory(${SDL3_SRC} sdl3 EXCLUDE_FROM_ALL)

file(GLOB SRC ${ENGINE}/src/util/*.c ${ENGINE}/src/format/*.c ${ENGINE}/src/model/*.c ${ENGINE}/src/gfx/*.c
	${ENGINE}/src/game/*.c ${ENGINE}/src/app/*.c ${ENGINE}/src/pack/*.c ${ENGINE}/src/script/*.c ${ENGINE}/src/extract/*.c ${ENGINE}/src/emu/*.c
	${ENGINE}/src/platform/*.c)

file(GLOB LUA_SRC ${ENGINE}/third_party/lua/*.c)
foreach(skip lua luac linit loslib liolib ldblib)
	list(REMOVE_ITEM LUA_SRC ${ENGINE}/third_party/lua/${skip}.c)
endforeach()
add_library(lua STATIC ${LUA_SRC})
target_include_directories(lua PUBLIC ${ENGINE}/third_party/lua)
target_compile_options(lua PRIVATE -w)

include(${ENGINE}/version.cmake)
add_executable(OpenGroove ${SRC} ${BUST_VERSION_SRC} ${CMAKE_CURRENT_SOURCE_DIR}/availability.m)
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/availability.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
# a plain executable: build.sh makes the bundle
set_target_properties(OpenGroove PROPERTIES MACOSX_BUNDLE OFF)
target_include_directories(OpenGroove PRIVATE ${ENGINE}/src)
# BUST_CONSOLE_SOCKET: the debug console's control socket, opened by BUST_CONSOLE=<port> in env.txt (.claude/docs/engine/IOS.md)
target_compile_definitions(OpenGroove PRIVATE BUST_GLES BUST_CONSOLE_SOCKET)
if(BUST_IOS_VULKAN)
	target_compile_definitions(OpenGroove PRIVATE BUST_VULKAN)
	target_include_directories(OpenGroove PRIVATE ${MOLTENVK}/MoltenVK/include)
	# glslang, the back end's shader compiler (src/gfx/shc.h), fetched into -DGLSLANG_DEPS and linked in
	include(${ENGINE}/glslang.cmake)
	target_link_libraries(OpenGroove PRIVATE ${BUST_GLSLANG_LIBS})
endif()
option(BUST_RELEASE "A release build: no debug tools, no log file" OFF)
if(BUST_RELEASE)
	target_compile_definitions(OpenGroove PRIVATE BUST_RELEASE)
endif()
target_compile_options(OpenGroove PRIVATE -Wall -Wno-unused-parameter)
# an ad-hoc signature: the installer (SideStore, AltStore) signs the app again with the user's certificate
target_link_options(OpenGroove PRIVATE -Wl,-adhoc_codesign -Wl,-dead_strip)
target_link_libraries(OpenGroove PRIVATE lua SDL3::SDL3-static m)
