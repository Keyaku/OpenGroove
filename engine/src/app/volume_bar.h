/* volume_bar.h — the media volume's bar (Android: the activity takes the volume keys without the system's slider, which opens
 * over the screen's right side where the face buttons are; BustActivity.dispatchKeyEvent): a slim bar at the top centre,
 * 1.5 s after the last change, sliding down in and back up out. */
#ifndef BUST_APP_VOLUME_BAR_H
#define BUST_APP_VOLUME_BAR_H

#include "../gfx/gfx.h"

/* A new level: the bar slides in when it was not showing, stays in place while it is, and slides back in from where it was
 * when it was sliding out. */
void bust_volume_bar_show(int level, int max);

/* Takes the system's last change (Android) and draws the bar while it shows, over the frame being drawn (before bust_gfx_end):
 * on the renderer's screen layer of layer_w x layer_h, where the touch buttons are, clear of them and of PAUSE in the
 * corners; 0 x 0: in the drawing space. */
void bust_volume_bar_draw(bust_renderer *r, int layer_w, int layer_h);

#endif
