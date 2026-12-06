/* vk_loader.h — the Vulkan library for the tests that draw without a window: its vkGetInstanceProcAddr, or NULL. */
#ifndef BUST_TEST_VK_LOADER_H
#define BUST_TEST_VK_LOADER_H

#include <SDL3/SDL.h>

#include "../src/gfx/gfx_vk.h"

/* The library stays loaded until the test ends. */
static bust_vk_getproc test_vk_getproc(void)
{
#ifdef _WIN32
	static char const *const names[] = { "vulkan-1.dll" };
#else
	static char const *const names[] = { "libvulkan.so.1", "libvulkan.so" };
#endif
	for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
		SDL_SharedObject *const lib = SDL_LoadObject(names[i]);
		if (lib) {
			return (bust_vk_getproc)SDL_LoadFunction(lib, "vkGetInstanceProcAddr");
		}
	}
	return NULL;
}

#endif
