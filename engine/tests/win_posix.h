/* win_posix.h — the POSIX calls the tests use that Windows' C library lacks. The builds include it ahead of every test there
 * (Makefile, CMakeLists.txt); elsewhere it is not used. */
#ifndef BUST_TEST_WIN_POSIX_H
#define BUST_TEST_WIN_POSIX_H

#ifdef _WIN32
#include <stdlib.h>

#include <direct.h>
#include <sys/stat.h>

static inline int win_setenv(char const *const name, char const *const value, int const overwrite)
{
	if (!overwrite && getenv(name)) {
		return 0;
	}
	return _putenv_s(name, value);
}

/* an empty value removes the variable on Windows */
static inline int win_unsetenv(char const *const name) { return _putenv_s(name, ""); }

#define setenv(name, value, overwrite) win_setenv(name, value, overwrite)
#define unsetenv(name) win_unsetenv(name)
#define mkdir(path, mode) _mkdir(path)
#endif

#endif
