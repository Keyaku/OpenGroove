/* availability.m — what `@available` / `__builtin_available` calls at run time (SDL's Objective-C code), which Apple's
 * clang takes from compiler-rt's libclang_rt.ios.a and a Linux LLVM does not ship: the running iOS's version against the
 * one asked. The platform argument is ignored (iOS only). */
#include <stdint.h>

#import <Foundation/Foundation.h>

static NSOperatingSystemVersion os_version(void)
{
	static NSOperatingSystemVersion v;
	static dispatch_once_t once;
	dispatch_once(&once, ^{ v = [[NSProcessInfo processInfo] operatingSystemVersion]; });
	return v;
}

int32_t __isOSVersionAtLeast(int32_t major, int32_t minor, int32_t subminor)
{
	NSOperatingSystemVersion v = os_version();
	if (v.majorVersion != major) return v.majorVersion > major;
	if (v.minorVersion != minor) return v.minorVersion > minor;
	return v.patchVersion >= subminor;
}

int32_t __isPlatformVersionAtLeast(uint32_t platform, uint32_t major, uint32_t minor, uint32_t subminor)
{
	(void)platform;
	return __isOSVersionAtLeast((int32_t)major, (int32_t)minor, (int32_t)subminor);
}
