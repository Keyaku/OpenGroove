/* volume_bar.c — see volume_bar.h. */
#include "volume_bar.h"

#include <string.h>

#include "../platform/sdl.h"
#if defined(__ANDROID__)
#include "../platform/android.h"
#endif

static struct {
	int level, max;
	u64 at;     /* the last change: the bar stays 1.5 s after it (0 not shown) */
	u64 in_at;  /* the slide in's start: a change while the bar shows keeps it in place */
} g_vol;

#define VOL_SHOW 1500000u   /* shown this long after the last change */
#define VOL_SLIDE 150000u   /* sliding in or out */

/* How far the bar is out of place: 0 in place, 1 above the top; `age` since the last change, `in_age` since the slide in
 * began. */
static f32 volume_bar_out(u64 const age, u64 const in_age)
{
	if (in_age < VOL_SLIDE) {
		return 1.0f - (f32)in_age / (f32)VOL_SLIDE;
	}
	if (age > VOL_SHOW - VOL_SLIDE) {
		return (f32)(age - (VOL_SHOW - VOL_SLIDE)) / (f32)VOL_SLIDE;
	}
	return 0.0f;
}

void bust_volume_bar_show(int const level, int const max)
{
	u64 const now = bust_platform_micros();
	f32 const out = g_vol.at ? volume_bar_out(now - g_vol.at, now - g_vol.in_at) : 1.0f;
	g_vol.level = level;
	g_vol.max = max;
	g_vol.in_at = now - (u64)((1.0f - out) * (f32)VOL_SLIDE);
	g_vol.at = now;
}

static void vol_poly(bust_renderer *const r, f32 const *const x, f32 const *const y, int const n, u32 const rgb, bust_blend const blend)
{
	bust_poly p;
	memset(&p, 0, sizeof p);
	p.nverts = n;
	p.double_sided = true;
	p.blend = blend;
	for (int k = 0; k < n; k++) {
		p.x[k] = x[k]; p.y[k] = y[k]; p.r[k] = (u8)(rgb >> 16); p.g[k] = (u8)(rgb >> 8); p.b[k] = (u8)rgb;
	}
	bust_gfx_submit(r, &p);
}

static void vol_rect(bust_renderer *const r, f32 const x, f32 const y, f32 w, f32 const h, u32 const rgb, bust_blend const blend)
{
	f32 const xs[4] = { x, x + w, x + w, x }, ys[4] = { y, y, y + h, y + h };
	vol_poly(r, xs, ys, 4, rgb, blend);
}

void bust_volume_bar_draw(bust_renderer *const r, int const layer_w, int const layer_h)
{
#if defined(__ANDROID__)
	int lv = 0, mx = 0;
	if (bust_android_take_volume(&lv, &mx)) {
		bust_volume_bar_show(lv, mx);
	}
#endif
	if (!g_vol.at || g_vol.max <= 0) {
		return;
	}
	u64 const now = bust_platform_micros(), age = now - g_vol.at, in_age = now - g_vol.in_at;
	if (age >= VOL_SHOW) {
		g_vol.at = 0; return;
	}
	f32 w = (f32)bust_gfx_width(r), top = (f32)bust_gfx_view_top(r);
	bool const scr = layer_w > 0 && bust_gfx_screen_begin(r, layer_w, layer_h);
	if (scr) {
		w = (f32)layer_w; top = 0.0f;
	}
	f32 const bh = 14.0f, bw = w / 3.0f < 150.0f ? w / 3.0f : 150.0f, x = (w - bw) * 0.5f;
	f32 const out = volume_bar_out(age, in_age);
	f32 const y = top + 6.0f - out * (bh + 8.0f);
	vol_rect(r, x, y, bw, bh, 0x101018u, BUST_BLEND_AVG);
	/* the speaker: a box and its cone; struck through at 0 */
	f32 const sx = x + 6.0f, cy = y + bh * 0.5f;
	vol_rect(r, sx, cy - 2.0f, 3.0f, 4.0f, 0xe0e0e0u, BUST_BLEND_OPAQUE);
	{
		f32 const tx[4] = { sx + 3.0f, sx + 8.0f, sx + 8.0f, sx + 3.0f }, ty[4] = { cy - 2.0f, cy - 5.0f, cy + 5.0f, cy + 2.0f };
		vol_poly(r, tx, ty, 4, 0xe0e0e0u, BUST_BLEND_OPAQUE);
	}
	if (g_vol.level == 0) {
		f32 const ax[4] = { sx - 1.0f, sx, sx + 10.0f, sx + 9.0f }, ay[4] = { cy - 6.0f, cy - 7.0f, cy + 6.0f, cy + 7.0f };
		vol_poly(r, ax, ay, 4, 0xff4040u, BUST_BLEND_OPAQUE);
	}
	/* the track and the level on it, one notch a step when the steps are wide enough to tell apart */
	f32 const tx0 = x + 20.0f, tw = bw - 26.0f, ty0 = cy - 2.0f;
	vol_rect(r, tx0, ty0, tw, 4.0f, 0x404050u, BUST_BLEND_OPAQUE);
	vol_rect(r, tx0, ty0, tw * (f32)g_vol.level / (f32)g_vol.max, 4.0f, 0xf0f0f0u, BUST_BLEND_OPAQUE);
	if (tw / (f32)g_vol.max >= 4.0f) {
		for (int k = 1; k < g_vol.max; k++) {
			vol_rect(r, tx0 + tw * (f32)k / (f32)g_vol.max - 0.5f, ty0, 1.0f, 4.0f, 0x101018u, BUST_BLEND_OPAQUE);
		}
	}
	if (scr) {
		bust_gfx_screen_end(r);
	}
}
