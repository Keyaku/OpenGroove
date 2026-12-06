# The version the program prints (--version, the log's first line), for every CMake build of the engine: BUST_VERSION, else
# the VERSION file beside this script (the release jobs write the tag there), else `git describe` at configure time (the
# Makefile's rule; here it is fixed until the next configure). Sets BUST_VERSION_SRC, the generated source to compile in.
if(NOT BUST_VERSION AND EXISTS ${CMAKE_CURRENT_LIST_DIR}/VERSION)
	file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/VERSION BUST_VERSION LIMIT_COUNT 1)
endif()
if(NOT BUST_VERSION)
	execute_process(COMMAND git describe --tags --always --dirty WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
		OUTPUT_VARIABLE BUST_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(NOT BUST_VERSION)
	set(BUST_VERSION unknown)
endif()
set(BUST_VERSION_SRC ${CMAKE_CURRENT_BINARY_DIR}/version.c)
file(WRITE ${BUST_VERSION_SRC} "const char bust_version[] = \"${BUST_VERSION}\";\n")
