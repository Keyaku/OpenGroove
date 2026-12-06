/* view.h — how a framebuffer of any shape shows the console's picture.
 *
 * The original draws and displays a 512x256 framebuffer (DISPENV 0x800674c0: disp 512x256, screen y 16 h 256, PAL), shown
 * at 4:3: a pixel is (4/3) / (512/256) = 2/3 as wide as it is tall. The projection's screen origin (OFY 128), the sky's
 * panorama and the HUD are laid out in that *console space*: 256 units tall, 512 wide at 4:3.
 *
 * A wider screen shows more of the world to the sides and keeps the height (Hor+). A framebuffer of W x H pixels shows
 *
 *     view_h = 256,   view_w = picture_aspect * 384
 *
 * units, where the picture's aspect is W/H for square pixels and 4/3 for the console's own 512x256 shape. The renderer
 * scales the space onto the framebuffer (`bust_gfx_set_view`) and the projection shifts x by half the extra width.
 *
 *   512x256 (the console's)  -> 512 x 256, shift   0
 *   1440x1080 (4:3)          -> 512 x 256, shift   0
 *   1920x1080 (16:9)         -> 683 x 256, shift  85
 *   2560x1080 (21:9)         -> 910 x 256, shift 199
 *
 * A frame narrower than 4:3 keeps the 512 units' width and shows more height instead, the console's 256 lines centred in it
 * (the view's y origin -y_shift; the 2D layer's fit, .claude/docs/engine/LAYOUT.md):
 *
 *   1280x1024 (5:4)          -> 512 x 273, y shift   8
 *   1080x1920 (9:16)         -> 512 x 607, y shift 175
 */
#ifndef BUST_APP_VIEW_H
#define BUST_APP_VIEW_H

#include "../util/bust_a_groove.h"

enum {
	BUST_VIEW_HEIGHT = 256,
	BUST_VIEW_BASE_WIDTH = 512,
};

typedef struct {
	int fb_w, fb_h;        /* the framebuffer, in pixels */
	int view_w, view_h;    /* the drawing space, in console units */
	int x_shift;           /* added to the projection's x */
	int y_shift;           /* a frame narrower than 4:3: the units above the console's 256 lines (the view's y origin is -y_shift) */
	f32 unit_aspect;       /* a console unit's width over its height: always 2/3 */
	f32 picture_aspect;    /* the picture's width over its height */
} bust_view;

/* True for the console's own shape, 512:256 (and so its multiples), whose
 * pixels are the anamorphic ones. */
bool bust_view_is_console_shape(int fb_w, int fb_h);

void bust_view_for(int fb_w, int fb_h, bust_view *out);

#endif
