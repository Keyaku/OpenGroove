/* view.c — see view.h. */
#include "view.h"

/* The console's pixel: (4/3) / (512/256). */
#define CONSOLE_PIXEL_ASPECT (2.0f / 3.0f)

bool bust_view_is_console_shape(int fb_w, int fb_h)
{
	return fb_w > 0 && fb_h > 0
		&& (long)fb_w * BUST_VIEW_HEIGHT == (long)fb_h * BUST_VIEW_BASE_WIDTH;
}

void bust_view_for(int fb_w, int fb_h, bust_view *const out)
{
	if (fb_w < 1) {
		fb_w = 1;
	}
	if (fb_h < 1) {
		fb_h = 1;
	}
	out->fb_w = fb_w;
	out->fb_h = fb_h;
	out->unit_aspect = CONSOLE_PIXEL_ASPECT;
	/* The framebuffer's pixels are the console's anamorphic ones only at the
	 * console's own shape; otherwise they are square. */
	f32 const fb_pixel_aspect = bust_view_is_console_shape(fb_w, fb_h) ? CONSOLE_PIXEL_ASPECT : 1.0f;
	out->picture_aspect = fb_pixel_aspect * (f32)fb_w / (f32)fb_h;
	out->view_h = BUST_VIEW_HEIGHT;
	/* view_w * 2/3 = aspect * 256, so view_w = aspect * 384. */
	out->view_w = (int)(out->picture_aspect * 384.0f + 0.5f);
	out->y_shift = 0;
	if (out->view_w < BUST_VIEW_BASE_WIDTH) {
		/* narrower than 4:3: the 512 units kept, the height grows (Vert+), the 256 lines centred in it */
		out->view_w = BUST_VIEW_BASE_WIDTH;
		out->view_h = (int)(BUST_VIEW_BASE_WIDTH * CONSOLE_PIXEL_ASPECT / out->picture_aspect + 0.5f);
		out->y_shift = (out->view_h - BUST_VIEW_HEIGHT) / 2;
	}
	out->x_shift = (out->view_w - BUST_VIEW_BASE_WIDTH) / 2;
}
