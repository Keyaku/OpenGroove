/* sdl_no_video.h — sdl.c on a machine whose SDL is built without its video subsystem (util/machine.h
 * BUST_MACHINE_NO_VIDEO): the machine's graphics chip shows the frames and there is no window. Each call sdl.c makes about
 * a window, a display, SDL's own renderer, the mouse, the clipboard or typed text answers here as SDL does when there is
 * none, so that the program names none of SDL's video code and the link leaves it out (a PSP holds all its code in
 * memory: .claude/docs/engine/PSP.md "Memory"). Included by sdl.c alone, after SDL's headers.
 */
#ifndef BUST_PLATFORM_SDL_NO_VIDEO_H
#define BUST_PLATFORM_SDL_NO_VIDEO_H

#include <SDL3/SDL.h>

#include "../util/machine.h"

/* The arguments are evaluated and dropped: what is passed stays used to the compiler. */
static inline void nv_drop(int const n, ...) { (void)n; }
static inline bool nv_ints(int *const a, int *const b)
{
	if (a) {
		*a = 0;
	}
	if (b) {
		*b = 0;
	}
	return false;
}
static inline SDL_MouseButtonFlags nv_floats(float *const a, float *const b)
{
	if (a) {
		*a = 0.0f;
	}
	if (b) {
		*b = 0.0f;
	}
	return 0;
}
/* The machine's one screen (util/machine.h BUST_MACHINE_SCREEN_W, _H), as the one display with its one mode. */
static SDL_DisplayMode const nv_screen = { .displayID = 1, .format = SDL_PIXELFORMAT_ABGR8888, .w = BUST_MACHINE_SCREEN_W,
	.h = BUST_MACHINE_SCREEN_H, .pixel_density = 1.0f, .refresh_rate = 60.0f };
static inline SDL_DisplayMode **nv_modes(int *const count)
{
	SDL_DisplayMode **const list = SDL_malloc(2 * sizeof *list + sizeof **list);   /* SDL's shape: one block, freed as one */
	if (count) {
		*count = list ? 1 : 0;
	}
	if (list) {
		SDL_DisplayMode *const mode = (SDL_DisplayMode *)(list + 2);
		*mode = nv_screen;
		list[0] = mode;
		list[1] = NULL;
	}
	return list;
}

static inline bool nv_false(int const n, ...) { (void)n; return false; }
#define NV_FALSE(...) nv_false(0, __VA_ARGS__)
#define NV_VOID(...) nv_drop(0, __VA_ARGS__)

/* windows */
#define SDL_CreateWindow(...) (nv_drop(0, __VA_ARGS__), (SDL_Window *)NULL)
#define SDL_CreateWindowWithProperties(...) (nv_drop(0, __VA_ARGS__), (SDL_Window *)NULL)
#define SDL_DestroyWindow NV_VOID
#define SDL_GetWindowSize(win, w, h) (nv_drop(0, win), nv_ints(w, h))
#define SDL_GetWindowSizeInPixels(win, w, h) (nv_drop(0, win), nv_ints(w, h))
#define SDL_GetWindowSafeArea NV_FALSE
#define SDL_GetWindowFlags(...) (nv_drop(0, __VA_ARGS__), (SDL_WindowFlags)0)
#define SDL_GetWindowID(...) (nv_drop(0, __VA_ARGS__), (SDL_WindowID)0)
#define SDL_GetWindowProperties(...) (nv_drop(0, __VA_ARGS__), (SDL_PropertiesID)0)
#define SDL_GetWindowDisplayScale(...) (nv_drop(0, __VA_ARGS__), 0.0f)
#define SDL_SetWindowFullscreen NV_FALSE
#define SDL_SetWindowFullscreenMode NV_FALSE
#define SDL_SetWindowSize NV_FALSE
#define SDL_SetWindowPosition NV_FALSE
#define SDL_SetWindowIcon NV_FALSE
#define SDL_SetWindowRelativeMouseMode NV_FALSE
#define SDL_SyncWindow NV_FALSE

/* displays */
#define SDL_GetCurrentVideoDriver() ((char const *)NULL)
#define SDL_GetPrimaryDisplay() ((SDL_DisplayID)1)
#define SDL_GetDisplayForWindow(...) (nv_drop(0, __VA_ARGS__), (SDL_DisplayID)0)
#define SDL_GetDesktopDisplayMode(...) (nv_drop(0, __VA_ARGS__), &nv_screen)
#define SDL_GetFullscreenDisplayModes(display, count) (nv_drop(0, display), nv_modes(count))
#define SDL_GetClosestFullscreenDisplayMode NV_FALSE
#define SDL_GetDisplayUsableBounds NV_FALSE

/* SDL's renderer, its textures and surfaces */
#define SDL_CreateRenderer(...) (nv_drop(0, __VA_ARGS__), (SDL_Renderer *)NULL)
#define SDL_DestroyRenderer NV_VOID
#define SDL_CreateTexture(...) (nv_drop(0, __VA_ARGS__), (SDL_Texture *)NULL)
#define SDL_DestroyTexture NV_VOID
#define SDL_UpdateTexture NV_FALSE
#define SDL_SetTextureScaleMode NV_FALSE
#define SDL_RenderTexture NV_FALSE
#define SDL_RenderClear NV_FALSE
#define SDL_RenderPresent NV_FALSE
#define SDL_SetRenderTarget NV_FALSE
#define SDL_SetRenderVSync NV_FALSE
#define SDL_SetRenderDrawColor NV_FALSE
#define SDL_GetCurrentRenderOutputSize(renderer, w, h) (nv_drop(0, renderer), nv_ints(w, h))
#define SDL_CreateSurface(...) (nv_drop(0, __VA_ARGS__), (SDL_Surface *)NULL)
#define SDL_CreateSurfaceFrom(...) (nv_drop(0, __VA_ARGS__), (SDL_Surface *)NULL)
#define SDL_DestroySurface NV_VOID

/* OpenGL through SDL */
#define SDL_GL_SetAttribute NV_FALSE
#define SDL_GL_CreateContext(...) (nv_drop(0, __VA_ARGS__), (SDL_GLContext)NULL)
#define SDL_GL_DestroyContext NV_FALSE
#define SDL_GL_MakeCurrent NV_FALSE
#define SDL_GL_SetSwapInterval NV_FALSE
#define SDL_GL_SwapWindow NV_FALSE
#define SDL_GL_GetProcAddress(...) (nv_drop(0, __VA_ARGS__), (SDL_FunctionPointer)NULL)

/* the mouse, typed text, the clipboard */
#define SDL_ShowCursor() false
#define SDL_HideCursor() false
#define SDL_GetMouseState(x, y) nv_floats(x, y)
#define SDL_GetGlobalMouseState(x, y) nv_floats(x, y)
#define SDL_StartTextInput NV_FALSE
#define SDL_StartTextInputWithProperties NV_FALSE
#define SDL_StopTextInput NV_FALSE
#define SDL_TextInputActive NV_FALSE
#define SDL_ScreenKeyboardShown NV_FALSE
#define SDL_HasKeyboard() false
#define SDL_HasClipboardText() false
#define SDL_SetClipboardText NV_FALSE
#define SDL_GetClipboardText() SDL_strdup("")

#endif
