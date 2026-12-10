# glslang.cmake — glslang, Khronos' GLSL compiler (BSD-3-Clause and others: its LICENSE.txt), as part of a CMake build:
# the Vulkan back end compiles a shader effect's GLSL with it (src/gfx/shc.h). Its release's source, fetched once into
# GLSLANG_DEPS (default: the build directory's deps/) and checked by SHA-256, or the tree GLSLANG_SRC names; only the
# GLSL front end and the SPIR-V writer are built (no HLSL, no optimiser, no tools), as static libraries. Its build
# needs a C++17 compiler and Python 3. tools/glslang.sh reads the version and the hash from the two lines below.
set(BUST_GLSLANG_VERSION 16.6.0)
set(BUST_GLSLANG_SHA256 9c09b901149c729df745057dafa815278aaa101b84d2b6e14f16a42de52f97f2)

if(NOT GLSLANG_SRC)
	if(NOT GLSLANG_DEPS)
		set(GLSLANG_DEPS ${CMAKE_BINARY_DIR}/deps)
	endif()
	set(GLSLANG_SRC ${GLSLANG_DEPS}/glslang-${BUST_GLSLANG_VERSION})
	if(NOT EXISTS ${GLSLANG_SRC}/CMakeLists.txt)
		set(tgz ${GLSLANG_DEPS}/glslang-${BUST_GLSLANG_VERSION}.tar.gz)
		file(DOWNLOAD https://github.com/KhronosGroup/glslang/archive/refs/tags/${BUST_GLSLANG_VERSION}.tar.gz ${tgz}
			EXPECTED_HASH SHA256=${BUST_GLSLANG_SHA256} STATUS got)
		list(GET got 0 code)
		if(NOT code EQUAL 0)
			file(REMOVE ${tgz})
			message(FATAL_ERROR "glslang ${BUST_GLSLANG_VERSION} could not be fetched (${got}): set GLSLANG_SRC to its source tree, or build without Vulkan")
		endif()
		file(ARCHIVE_EXTRACT INPUT ${tgz} DESTINATION ${GLSLANG_DEPS})
	endif()
endif()

enable_language(CXX)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory(${GLSLANG_SRC} glslang EXCLUDE_FROM_ALL)
set(BUST_GLSLANG_LIBS glslang glslang-default-resource-limits)
# built for size, a function a section, so that the link drops what the engine's one entry point never reaches (the
# engine's targets link with --gc-sections or -dead_strip): it runs once for an effect on a machine (vk_fx.h's cache)
if(NOT MSVC)
	foreach(lib ${BUST_GLSLANG_LIBS})
		target_compile_options(${lib} PRIVATE -Os -ffunction-sections -fdata-sections)
	endforeach()
endif()
