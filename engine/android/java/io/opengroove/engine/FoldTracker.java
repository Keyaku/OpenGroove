package io.opengroove.engine;

import android.app.Activity;
import android.graphics.Rect;
import android.view.View;
import androidx.core.content.ContextCompat;
import androidx.window.java.layout.WindowInfoTrackerCallbackAdapter;
import androidx.window.layout.DisplayFeature;
import androidx.window.layout.FoldingFeature;
import androidx.window.layout.WindowInfoTracker;
import androidx.window.layout.WindowLayoutInfo;

/* A fold's hinge, or the gap between two screens, from Jetpack WindowManager (WindowInfoTracker's WindowLayoutInfo), handed
 * to the engine as BustActivity.foldChanged. Only a separating FoldingFeature counts: a hinge between two screens always, a
 * fold while half open; a fold held flat is one screen. Its bounds are in the window's pixels and the engine's are the game
 * surface's, so they are moved by the surface's place in the window and clipped to it, again whenever the surface's layout
 * changes. Listening runs from onStart to onStop (the tracker sends the current layout on each start); the device's own
 * WindowManager library (uses-library androidx.window.extensions, or the older sidecar) is what reports a fold, and a device
 * without one reports none. */
final class FoldTracker implements androidx.core.util.Consumer<WindowLayoutInfo>, View.OnLayoutChangeListener {
	private final Activity mActivity;
	private final WindowInfoTrackerCallbackAdapter mTracker;
	private View mSurface;
	/* the separating feature's bounds in the window, null when there is none */
	private Rect mFold;

	FoldTracker(Activity activity) {
		mActivity = activity;
		mTracker = new WindowInfoTrackerCallbackAdapter(WindowInfoTracker.getOrCreate(activity));
	}

	void start(View surface) {
		mSurface = surface;
		if (surface != null) surface.addOnLayoutChangeListener(this);
		mTracker.addWindowLayoutInfoListener(mActivity, ContextCompat.getMainExecutor(mActivity), this);
	}

	void stop() {
		mTracker.removeWindowLayoutInfoListener(this);
		if (mSurface != null) mSurface.removeOnLayoutChangeListener(this);
		mSurface = null;
	}

	@Override
	public void accept(WindowLayoutInfo info) {
		android.util.Log.i("bust", "folds: " + info);
		Rect fold = null;
		for (DisplayFeature f : info.getDisplayFeatures()) {
			if (f instanceof FoldingFeature && ((FoldingFeature) f).isSeparating()) {
				fold = f.getBounds();
				break;
			}
		}
		mFold = fold;
		send();
	}

	@Override
	public void onLayoutChange(View v, int l, int t, int r, int b, int ol, int ot, int or, int ob) {
		if (r - l != or - ol || b - t != ob - ot || l != ol || t != ot) send();
	}

	private void send() {
		BustActivity.foldChanged(mFold == null ? null : inSurface(mFold, mSurface));
	}

	/* A rectangle in the window's pixels as the surface's, clipped to it; a fold's zero-width line keeps its zero width.
	 * Null when nothing of it is on the surface. */
	static Rect inSurface(Rect window, View surface) {
		if (surface == null) return new Rect(window);
		int[] at = new int[2];
		surface.getLocationInWindow(at);
		return clip(window, at[0], at[1], surface.getWidth(), surface.getHeight());
	}

	static Rect clip(Rect window, int sx, int sy, int sw, int sh) {
		final int l = Math.max(window.left - sx, 0), t = Math.max(window.top - sy, 0);
		final int r = Math.min(window.right - sx, sw), b = Math.min(window.bottom - sy, sh);
		if (r < l || b < t || l > sw || t > sh) return null;
		return new Rect(l, t, r, b);
	}
}
