# The engine as libmain.so for the APK (build.sh drives this with the NDK's toolchain file).
#   -DSDL3_SRC=<SDL3 source tree>
#   -DBUST_VULKAN=OFF leaves the Vulkan back end out (the NDK carries its headers; glslang, its shader compiler, is
#   fetched into -DGLSLANG_DEPS and linked in: ../glslang.cmake)
cmake_minimum_required(VERSION 3.10)
project(bust_android C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(ENGINE ${CMAKE_CURRENT_SOURCE_DIR}/..)

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
add_subdirectory(${SDL3_SRC} sdl3)

file(GLOB SRC ${ENGINE}/src/util/*.c ${ENGINE}/src/format/*.c ${ENGINE}/src/model/*.c ${ENGINE}/src/gfx/*.c
	${ENGINE}/src/game/*.c ${ENGINE}/src/app/*.c ${ENGINE}/src/pack/*.c ${ENGINE}/src/script/*.c ${ENGINE}/src/extract/*.c ${ENGINE}/src/emu/*.c
	${ENGINE}/src/platform/*.c)
list(REMOVE_ITEM SRC ${ENGINE}/src/platform/debugd.c)

file(GLOB LUA_SRC ${ENGINE}/third_party/lua/*.c)
foreach(skip lua luac linit loslib liolib ldblib)
	list(REMOVE_ITEM LUA_SRC ${ENGINE}/third_party/lua/${skip}.c)
endforeach()
add_library(lua STATIC ${LUA_SRC})
target_include_directories(lua PUBLIC ${ENGINE}/third_party/lua)
target_compile_options(lua PRIVATE -w)

include(${ENGINE}/version.cmake)
add_library(main SHARED ${SRC} ${BUST_VERSION_SRC})
target_include_directories(main PRIVATE ${ENGINE}/src)
target_compile_definitions(main PRIVATE BUST_GLES)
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
target_link_libraries(main PRIVATE lua SDL3::SDL3 m log android EGL)
