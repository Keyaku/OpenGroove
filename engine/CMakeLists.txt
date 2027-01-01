# CMake build for the Bust a Groove engine. The Makefile does the same job on
# systems with make; this one covers MSVC, Xcode and anything else CMake knows.
#
#   cmake -B build && cmake --build build   (needs SDL3)
#   ctest --test-dir build   (set BUST_DISC to the disc tree for the data tests)
cmake_minimum_required(VERSION 3.10)
project(bust_a_groove C)
# the compilation database (compile_commands.json in the build directory), for clangd and other tools
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

file(GLOB SRC src/util/*.c src/format/*.c src/model/*.c src/gfx/*.c
	src/game/*.c src/app/*.c src/pack/*.c src/script/*.c src/extract/*.c src/emu/*.c src/net/*.c src/cheevos/*.c)

# Lua 5.4 (third_party/lua, MIT), as it ships, without the standalone interpreter and compiler and the libraries the
# runtime never opens (linit, os, io, debug).
file(GLOB LUA_SRC third_party/lua/*.c)
foreach(skip lua luac linit loslib liolib ldblib)
	list(REMOVE_ITEM LUA_SRC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua/${skip}.c)
endforeach()
add_library(lua STATIC ${LUA_SRC})
target_include_directories(lua PUBLIC third_party/lua)
# Monocypher 4.0.2 (third_party/monocypher, BSD-2-Clause or CC0): netplay's encryption (src/net/crypto.h), as it ships.
add_library(monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(monocypher PUBLIC third_party/monocypher)
# QR Code generator 1.8.0 (third_party/qrcodegen, MIT): a friend link drawn as a QR code (app/netplay.c), as it ships.
add_library(qrcodegen STATIC third_party/qrcodegen/qrcodegen.c)
target_include_directories(qrcodegen PUBLIC third_party/qrcodegen)
# miniupnpc 2.3.5 (third_party/miniupnpc, BSD-3-Clause): the router asked to forward the friends' port, as it ships
add_library(miniupnpc STATIC
	third_party/miniupnpc/addr_is_reserved.c
	third_party/miniupnpc/connecthostport.c
	third_party/miniupnpc/igd_desc_parse.c
	third_party/miniupnpc/minisoap.c
	third_party/miniupnpc/minissdpc.c
	third_party/miniupnpc/miniupnpc.c
	third_party/miniupnpc/miniwget.c
	third_party/miniupnpc/minixml.c
	third_party/miniupnpc/portlistingparse.c
	third_party/miniupnpc/receivedata.c
	third_party/miniupnpc/upnpcommands.c
	third_party/miniupnpc/upnpdev.c
	third_party/miniupnpc/upnperrors.c
	third_party/miniupnpc/upnpreplyparse.c)
target_include_directories(miniupnpc PUBLIC third_party/miniupnpc)
target_compile_definitions(miniupnpc PUBLIC MINIUPNP_STATICLIB PRIVATE MINIUPNPC_SET_SOCKET_TIMEOUT MINIUPNPC_GET_SRC_ADDR
	$<IF:$<BOOL:${WIN32}>,_WIN32_WINNT=0x0601,_DEFAULT_SOURCE> $<$<BOOL:${APPLE}>:_DARWIN_C_SOURCE>)
file(GLOB PLATFORM_SRC src/platform/*.c)
list(APPEND SRC ${PLATFORM_SRC})

set(MAIN_SRC src/app/main.c)
set(LIB_SRC ${SRC})
list(REMOVE_ITEM LIB_SRC ${CMAKE_CURRENT_SOURCE_DIR}/${MAIN_SRC})
# RetroAchievements (src/cheevos): built in; -DBUST_RETROACHIEVEMENTS=OFF leaves it out (no client, no request, no row in
# EXTRA; rcheevos is not compiled)
option(BUST_RETROACHIEVEMENTS "RetroAchievements (rcheevos)" ON)
if(BUST_RETROACHIEVEMENTS)
	# rcheevos 12.5.0 (third_party/rcheevos, MIT): RetroAchievements' runtime, server API and client (src/cheevos/cheevos.h), as it ships
	file(GLOB RC_SRC third_party/rcheevos/src/*.c third_party/rcheevos/src/rapi/*.c third_party/rcheevos/src/rcheevos/*.c
		third_party/rcheevos/src/rhash/*.c)
	add_library(rcheevos STATIC ${RC_SRC})
	target_include_directories(rcheevos PUBLIC third_party/rcheevos/include third_party/rcheevos/src)
	target_compile_definitions(rcheevos PRIVATE RC_DISABLE_LUA $<$<NOT:$<BOOL:${WIN32}>>:_DEFAULT_SOURCE> $<$<BOOL:${APPLE}>:_DARWIN_C_SOURCE>)
	target_compile_options(rcheevos PRIVATE -w)
endif()

# netplay's Bluetooth on macOS (CoreBluetooth)
if(APPLE)
	enable_language(OBJC)
	list(APPEND LIB_SRC src/net/bt_apple.m)
	set_source_files_properties(src/net/bt_apple.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
endif()

include(version.cmake)
list(APPEND MAIN_SRC ${BUST_VERSION_SRC})

add_library(bust STATIC ${LIB_SRC})
target_include_directories(bust PUBLIC src)
target_link_libraries(bust PUBLIC lua monocypher qrcodegen miniupnpc)
if(BUST_RETROACHIEVEMENTS)
	target_compile_definitions(bust PUBLIC BUST_CHEEVOS)
	target_link_libraries(bust PUBLIC rcheevos)
endif()
# the software renderer's threads (src/util/pool.c)
find_package(Threads REQUIRED)
target_link_libraries(bust PUBLIC Threads::Threads)
target_compile_definitions(bust PUBLIC BUST_ENGINE_SCRIPTS_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/scripts")
# a release build: the debug tools and the error line off until EXTRA > DEBUG or --debug switches them on
option(BUST_VULKAN "The Vulkan back end (needs the Vulkan headers, and glslang: glslang.cmake)" ON)
if(BUST_VULKAN)
	target_compile_definitions(bust PUBLIC BUST_VULKAN)
	# glslang, the back end's shader compiler (src/gfx/shc.h): its source fetched and built with the engine
	include(glslang.cmake)
	target_link_libraries(bust PUBLIC ${BUST_GLSLANG_LIBS})
	# the link keeps only what the engine reaches of it (glslang.cmake builds it a function a section)
	if(APPLE)
		target_link_options(bust PUBLIC -Wl,-dead_strip)
	elseif(NOT MSVC)
		target_link_options(bust PUBLIC -Wl,--gc-sections)
	endif()
endif()
option(BUST_RELEASE "A release build: no debug tools, no log file" OFF)
if(BUST_RELEASE)
	target_compile_definitions(bust PUBLIC BUST_RELEASE)
endif()
if(NOT WIN32)
	target_link_libraries(bust PUBLIC m)
	# the debug console's control socket (src/platform/debugd.h: --console, BUST_CONSOLE)
	target_compile_definitions(bust PUBLIC BUST_CONSOLE_SOCKET)
endif()
if(APPLE)
	target_compile_definitions(bust PUBLIC BUST_APPLE_BT)
	target_link_libraries(bust PUBLIC "-framework Foundation" "-framework CoreBluetooth")
endif()
find_package(SDL3 REQUIRED CONFIG)
target_link_libraries(bust PUBLIC SDL3::SDL3)
if(MSVC)
	target_compile_definitions(bust PUBLIC _CRT_SECURE_NO_WARNINGS)
endif()
if(WIN32)
	# Winsock (src/net/sock.h: the netplay links, the Bluetooth sockets); bcrypt (src/net/crypto.c: the system's randomness);
	# bthprops (src/net/bt_windows.c: the radio made discoverable while hosting); winhttp (src/cheevos/cheevos_http.c:
	# RetroAchievements' requests)
	target_link_libraries(bust PUBLIC ws2_32 bcrypt bthprops iphlpapi winhttp)
endif()

add_executable(bust_a_groove ${MAIN_SRC})
target_link_libraries(bust_a_groove bust)

# The open fonts beside the program (.claude/docs/engine/FONTS.md; the same pinned list as tools/fetch_fonts.sh): downloaded at
# configure time, checked by SHA-256, never in git; offline the configure goes on and the engine draws its built-in font.
set(FONTS_COMMIT 3e5667764ccfea32ce0c3d58a3a4756de890adc1)
foreach(entry
		"ofl/chango/Chango-Regular.ttf|Chango-Regular.ttf|3e566f4b881f24198fe1b6525aae970f9200078136e3416abc7ba0272d2f80d9"
		"ofl/chango/OFL.txt|Chango-OFL.txt|e98ce988fba1c138f4e7c0c5120809706ab1b24a3c29638ca83ab2ff082e08db"
		"ofl/rubikmonoone/RubikMonoOne-Regular.ttf|RubikMonoOne-Regular.ttf|b22624b6a36e543e942106edfccd198c50b57b65b924bfe02a6f0a5699429e6b"
		"ofl/rubikmonoone/OFL.txt|RubikMonoOne-OFL.txt|43d530580461a574f6dfed9e15af6a74e95f7c04d9bfa1174a63ff036e8eee07"
		"ofl/pressstart2p/PressStart2P-Regular.ttf|PressStart2P-Regular.ttf|034c77f1f05ec89421e4a63f0e3a4ca1ecf852cc6d2bf611f126f275728e017d"
		"ofl/pressstart2p/OFL.txt|PressStart2P-OFL.txt|705960c3281a5765ecc0b59bd4ed7ca59eed165748076bc2fc3e8fdbfeb944b0"
		"ofl/dotgothic16/DotGothic16-Regular.ttf|DotGothic16-Regular.ttf|3ad9af88726d42b40f7f365f0dcac785af73cf20ea6f1d5b44e57cc21150b8f1"
		"ofl/dotgothic16/OFL.txt|DotGothic16-OFL.txt|b6630c61ea078cacd7fabe37d14ffe557a0b45b06683374a9aa9e24262993e33")
	string(REPLACE "|" ";" parts "${entry}")
	list(GET parts 0 src)
	list(GET parts 1 dst)
	list(GET parts 2 hash)
	set(path "${CMAKE_BINARY_DIR}/fonts/${dst}")
	if(NOT EXISTS "${path}")
		file(DOWNLOAD "https://raw.githubusercontent.com/google/fonts/${FONTS_COMMIT}/${src}" "${path}.part" STATUS st TIMEOUT 60)
		list(GET st 0 code)
		set(got "")
		if(code EQUAL 0)
			file(SHA256 "${path}.part" got)
		endif()
		if(got STREQUAL hash)
			file(RENAME "${path}.part" "${path}")
		else()
			file(REMOVE "${path}.part")
			message(STATUS "fonts: ${dst} not fetched (offline or changed): the built-in font draws instead")
		endif()
	endif()
endforeach()

# The asset packer (the Makefile's `make pack`): converts a disc tree to a pack.
add_executable(bustpack tools/bustpack/main.c tools/bustpack/bundle.c)
target_link_libraries(bustpack bust)
# the netplay rendezvous server (.claude/docs/engine/NETPLAY.md "The internet"): a POSIX server
if(NOT WIN32)
	add_executable(opengroove-lobby tools/lobby/main.c)
	target_link_libraries(opengroove-lobby bust)
endif()

enable_testing()
file(GLOB TEST_SRC tests/*.c)
foreach(t ${TEST_SRC})
	get_filename_component(name ${t} NAME_WE)
	add_executable(${name} ${t})
	target_link_libraries(${name} bust)
	if(WIN32)   # the POSIX calls the tests use that Windows lacks
		target_compile_options(${name} PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/tests/win_posix.h)
	endif()
	add_test(NAME ${name} COMMAND ${name} "$ENV{BUST_DISC}")
endforeach()
