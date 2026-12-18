package io.opengroove.engine;

import android.app.Presentation;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.media.AudioManager;
import android.graphics.Point;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.KeyEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;
import org.libsdl.app.SDLActivity;
import java.util.ArrayList;
import java.util.List;

/* SDL3's activity; libmain.so holds the engine (its main is SDL_main). The command line comes from the launching
 * intent's "args" extra, split on spaces: adb shell am start -n io.opengroove.engine/.BustActivity -e args "--gl"
 * The static methods are the engine's calls (platform/android.c, over JNI, from the engine's thread). */
public class BustActivity extends SDLActivity {
	/* onStop since the last takeStopped(): the app was fully in the background (Home, another app), not only behind the
	 * recent apps' list or the notification shade (those take the window's focus alone) */
	private static volatile boolean sStopped;

	/* Wide only (SDL's hint "LandscapeLeft LandscapeRight"): both sides by the sensor, whatever the rotation lock, as on iOS;
	 * SDL asks for USER_LANDSCAPE, which the lock holds on one side. Anything else is SDL's. */
	@Override
	public void setOrientationBis(int w, int h, boolean resizable, String hint) {
		if (hint != null && hint.contains("LandscapeLeft") && hint.contains("LandscapeRight") && !hint.contains("Portrait")) {
			setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
			return;
		}
		super.setOrientationBis(w, h, resizable, hint);
	}

	/* DISPLAY OUT's EXTEND: the game's picture on an external display (HDMI, a wireless one), a Presentation holding one
	 * SurfaceView whose surface the engine draws into with an EGL surface of its own (platform/android.c); the phone's
	 * screen keeps the touch controller. sWantedMode: the display mode asked for (0 the display's own), -1 none wanted. */
	private static GamePresentation sPresentation;
	private static volatile int sWantedMode = -1;
	private DisplayManager.DisplayListener mDisplayListener;

	/* The engine's side (platform/android.c): a display came, went or changed; the presentation's surface (null when it
	 * is gone; the call returns once the engine no longer draws into the old one). */
	static native void nativeDisplaysChanged();
	/* An audio output came or went (OutputWatch). */
	static native void nativeOutputsChanged();
	/* The game data picked (pickGameData): an open descriptor the engine owns and the file's name, or -1 when cancelled. */
	static native void nativeGameDataPicked(int fd, String name);
	private static final int PICK_GAME_DATA = 0x4f47;
	static native void nativePresentationSurface(Surface surface, int width, int height);
	/* The media volume set by the volume keys (dispatchKeyEvent): the engine draws its own bar for it (platform/android.c). */
	static native void nativeVolumeChanged(int level, int max);
	/* A zip shared to the app or opened with it, copied into the app's cache: the engine installs it as a mod and deletes it. */
	static native void nativeModShared(String path);
	/* a friend link opened with the app (opengroove://friend/...) */
	static native void nativeLinkOpened(String link);
	/* A fold's hinge or two screens' gap in the game surface's pixels (x, y, w, h; all 0: none): the engine fits the picture
	 * before it and gives the controller the part beyond (platform/sdl.c bust_hinge_take). Jetpack WindowManager reports it
	 * (FoldTracker, from onStart to onStop); with none reported, BUST_HINGE (env.txt) simulates one. */
	static native void nativeFoldChanged(int x, int y, int w, int h);
	private FoldTracker mFolds;
	public static void foldChanged(android.graphics.Rect bounds) {
		try {
			if (bounds == null) nativeFoldChanged(0, 0, 0, 0);
			else nativeFoldChanged(bounds.left, bounds.top, bounds.width(), bounds.height());
		} catch (UnsatisfiedLinkError e) { /* the engine's library did not load */ }
	}

	/* The volume keys change the media volume here, without the system's slider (it opens over the screen's right side, where
	 * the touch face buttons are); the engine shows the level in a bar at the top of the screen. A device whose volume is
	 * fixed (the system has none to change) keeps the system's handling. */
	@Override
	public boolean dispatchKeyEvent(KeyEvent event) {
		final int k = event.getKeyCode();
		final boolean mute = k == KeyEvent.KEYCODE_VOLUME_MUTE && Build.VERSION.SDK_INT >= 23;
		if (k != KeyEvent.KEYCODE_VOLUME_UP && k != KeyEvent.KEYCODE_VOLUME_DOWN && !mute) return super.dispatchKeyEvent(event);
		AudioManager am = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
		if (am == null || am.isVolumeFixed()) return super.dispatchKeyEvent(event);
		if (event.getAction() == KeyEvent.ACTION_DOWN) {
			final int dir = k == KeyEvent.KEYCODE_VOLUME_UP ? AudioManager.ADJUST_RAISE
				: k == KeyEvent.KEYCODE_VOLUME_DOWN ? AudioManager.ADJUST_LOWER : AudioManager.ADJUST_TOGGLE_MUTE;
			try {
				if (dir == AudioManager.ADJUST_RAISE && Build.VERSION.SDK_INT >= 23 && am.isStreamMute(AudioManager.STREAM_MUSIC))
					am.adjustStreamVolume(AudioManager.STREAM_MUSIC, AudioManager.ADJUST_UNMUTE, 0);
				else am.adjustStreamVolume(AudioManager.STREAM_MUSIC, dir, 0);
			} catch (SecurityException e) {
				return super.dispatchKeyEvent(event);   /* Do Not Disturb's rules: the system's own handling */
			}
			final boolean muted = Build.VERSION.SDK_INT >= 23 && am.isStreamMute(AudioManager.STREAM_MUSIC);
			nativeVolumeChanged(muted ? 0 : am.getStreamVolume(AudioManager.STREAM_MUSIC), am.getStreamMaxVolume(AudioManager.STREAM_MUSIC));
		}
		return true;
	}

	@Override
	protected void onCreate(Bundle savedInstanceState) {
		/* Android/obb/<package> is made by the system when the app asks for it; the app's own mkdir there is refused, so
		 * without this an install made before the directory existed could not write its OBB (an import, a bundled pack) */
		getObbDir();
		super.onCreate(savedInstanceState);
		if (savedInstanceState == null) takeShared(getIntent());
		try {
			mFolds = new FoldTracker(this);
		} catch (Throwable e) {
			android.util.Log.w("bust", "folds: no window layout tracker", e);
			mFolds = null;   /* no fold reported: the picture keeps the whole screen */
		}
		if (Build.VERSION.SDK_INT >= 23) OutputWatch.start(this);
		DisplayManager dm = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
		if (dm == null) return;
		mDisplayListener = new DisplayManager.DisplayListener() {
			@Override public void onDisplayAdded(int id) { displaysChanged(); }
			@Override public void onDisplayRemoved(int id) { displaysChanged(); }
			@Override public void onDisplayChanged(int id) { displaysChanged(); }
		};
		dm.registerDisplayListener(mDisplayListener, null);
	}

	/* the activity is singleInstance: a share while it runs comes here */
	@Override
	protected void onNewIntent(Intent intent) {
		super.onNewIntent(intent);
		takeShared(intent);
	}

	/* A mod shared to the app (ACTION_SEND, a zip in EXTRA_STREAM) or opened with it (ACTION_VIEW: a file manager, a
	 * browser's download): its bytes copied on a thread of their own into the cache's shared/ directory, then handed to the
	 * engine (nativeModShared), which installs it as a file dropped on a desktop window is (the notice says what came of it). */
	private void takeShared(Intent intent) {
		if (intent == null) return;
		Uri uri = null;
		if (Intent.ACTION_VIEW.equals(intent.getAction())) uri = intent.getData();
		else if (Intent.ACTION_SEND.equals(intent.getAction())) uri = intent.getParcelableExtra(Intent.EXTRA_STREAM);
		if (uri == null) return;
		intent.setAction(Intent.ACTION_MAIN);   /* taken once */
		if ("opengroove".equalsIgnoreCase(uri.getScheme())) {
			try {
				nativeLinkOpened(uri.toString());
			} catch (UnsatisfiedLinkError e) {
				/* the engine not loaded yet: nothing to hand it to */
			}
			return;
		}
		final Uri from = uri;
		final java.io.File dir = new java.io.File(getCacheDir(), "shared");
		new Thread(new Runnable() {
			@Override
			public void run() {
				String name = displayName(from);
				if (name == null || name.isEmpty()) name = "shared.zip";
				name = name.replaceAll("[^A-Za-z0-9._ -]", "_");
				if (!name.toLowerCase(java.util.Locale.ROOT).endsWith(".zip")) name += ".zip";
				dir.mkdirs();
				java.io.File out = new java.io.File(dir, name);
				java.io.InputStream in = null;
				java.io.OutputStream os = null;
				try {
					in = getContentResolver().openInputStream(from);
					if (in == null) return;
					os = new java.io.FileOutputStream(out);
					byte[] buf = new byte[1 << 16];
					for (int n; (n = in.read(buf)) > 0; ) os.write(buf, 0, n);
				} catch (Exception e) {
					out.delete();
					return;
				} finally {
					try { if (in != null) in.close(); } catch (Exception e) { /* nothing to do */ }
					try { if (os != null) os.close(); } catch (Exception e) { /* nothing to do */ }
				}
				try {
					nativeModShared(out.getAbsolutePath());
				} catch (UnsatisfiedLinkError e) {
					out.delete();   /* the engine's library did not load: nothing will install it */
				}
			}
		}).start();
	}

	private String displayName(Uri uri) {
		if ("file".equals(uri.getScheme())) return uri.getLastPathSegment();
		Cursor c = null;
		try {
			c = getContentResolver().query(uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null);
			if (c != null && c.moveToFirst()) return c.getString(0);
		} catch (Exception e) {
			return null;
		} finally {
			if (c != null) c.close();
		}
		return null;
	}

	/* The system's audio outputs (Android 6 on; a class of its own, so an older system never loads the callback's). */
	private static final class OutputWatch extends android.media.AudioDeviceCallback {
		private static OutputWatch sWatch;

		static void start(Context c) {
			AudioManager am = (AudioManager) c.getSystemService(Context.AUDIO_SERVICE);
			if (am == null || sWatch != null) return;
			sWatch = new OutputWatch();
			am.registerAudioDeviceCallback(sWatch, null);
		}

		static void stop(Context c) {
			AudioManager am = (AudioManager) c.getSystemService(Context.AUDIO_SERVICE);
			if (am != null && sWatch != null) am.unregisterAudioDeviceCallback(sWatch);
			sWatch = null;
		}

		private static void changed() {
			try {
				nativeOutputsChanged();
			} catch (UnsatisfiedLinkError e) {
				/* the engine's library is not loaded yet: it asks when its stream starts */
			}
		}

		@Override public void onAudioDevicesAdded(android.media.AudioDeviceInfo[] d) { changed(); }
		@Override public void onAudioDevicesRemoved(android.media.AudioDeviceInfo[] d) { changed(); }
	}

	@Override
	protected void onDestroy() {
		if (Build.VERSION.SDK_INT >= 23) OutputWatch.stop(this);
		DisplayManager dm = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
		if (dm != null && mDisplayListener != null) dm.unregisterDisplayListener(mDisplayListener);
		dismissPresentation();
		super.onDestroy();
	}

	@Override
	protected void onStart() {
		super.onStart();
		updatePresentation();   /* shown again on the return when it is wanted */
		if (mFolds != null) {
			try {
				mFolds.start(mSurface);
			} catch (Throwable e) {
				android.util.Log.w("bust", "folds: the window layout tracker failed", e);
				mFolds = null;
			}
		}
	}

	private static void displaysChanged() {
		try {
			nativeDisplaysChanged();
		} catch (UnsatisfiedLinkError e) {
			/* the engine's library is not loaded yet */
		}
		updatePresentation();
	}

	@Override
	protected String[] getLibraries() {
		return new String[] { "SDL3", "main" };
	}

	@Override
	protected String[] getArguments() {
		String args = getIntent() != null ? getIntent().getStringExtra("args") : null;
		if (args == null || args.trim().isEmpty()) return new String[0];
		return args.trim().split("\\s+");
	}

	@Override
	protected void onStop() {
		sStopped = true;
		dismissPresentation();   /* the external display shows the system's mirror while the app is away */
		if (mFolds != null) {
			try {
				mFolds.stop();
			} catch (Throwable e) {
				android.util.Log.w("bust", "folds: the window layout tracker failed", e);
				mFolds = null;
			}
		}
		super.onStop();
	}

	/* The first display that takes a presentation (HDMI, a wireless display, the developer options' simulated ones). */
	private static Display presentationDisplay() {
		SDLActivity a = mSingleton;
		if (a == null) return null;
		DisplayManager dm = (DisplayManager) a.getSystemService(Context.DISPLAY_SERVICE);
		if (dm == null) return null;
		Display[] d = dm.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION);
		return d.length > 0 ? d[0] : null;
	}

	/* The external display's modes for the engine: id, width, height and refresh rate (rounded) per mode, the current one
	 * first (id 0 before Android 6.0, which picks no mode); empty without a presentation display. */
	public static int[] externalModes() {
		Display d = presentationDisplay();
		if (d == null) return new int[0];
		Point real = new Point();
		d.getRealSize(real);
		if (Build.VERSION.SDK_INT < 23) return new int[] { 0, real.x, real.y, Math.round(d.getRefreshRate()) };
		Display.Mode cur = d.getMode();
		Display.Mode[] modes = d.getSupportedModes();
		int[] out = new int[(modes.length + 1) * 4];
		int n = 0;
		out[n++] = cur.getModeId(); out[n++] = cur.getPhysicalWidth(); out[n++] = cur.getPhysicalHeight(); out[n++] = Math.round(cur.getRefreshRate());
		for (Display.Mode m : modes) {
			if (m.getModeId() == cur.getModeId()) continue;
			out[n++] = m.getModeId(); out[n++] = m.getPhysicalWidth(); out[n++] = m.getPhysicalHeight(); out[n++] = Math.round(m.getRefreshRate());
		}
		int[] r = new int[n];
		System.arraycopy(out, 0, r, 0, n);
		return r;
	}

	/* EXTEND on with a display mode (0: the display's own), or off (-1). */
	public static void setPresentation(int modeId) {
		sWantedMode = modeId;
		updatePresentation();
	}

	private static void updatePresentation() {
		final SDLActivity a = mSingleton;
		if (a == null) return;
		a.runOnUiThread(new Runnable() {
			@Override
			public void run() {
				int want = sWantedMode;
				Display d = presentationDisplay();
				if (want < 0 || d == null || a.isFinishing()) { dismissPresentation(); return; }
				if (sPresentation != null && sPresentation.getDisplay().getDisplayId() == d.getDisplayId() && sPresentation.mode == want
					&& sPresentation.isShowing()) return;
				dismissPresentation();
				sPresentation = new GamePresentation(a, d, want);
				try {
					sPresentation.show();
				} catch (WindowManager.InvalidDisplayException e) {
					sPresentation = null;   /* the display went in between */
				}
			}
		});
	}

	private static void dismissPresentation() {
		if (sPresentation == null) return;
		sPresentation.dismiss();   /* its surface's destruction tells the engine */
		sPresentation = null;
	}

	/* The touch buttons' rectangles (left, top, right, bottom in the window's pixels, four ints each): the system's back
	 * and home swipes from the screen's edges leave them to the game (Android 10 and later; the system honours 200 dp of
	 * each edge's height). */
	public static void setGestureExclusion(final int[] r) {
		if (Build.VERSION.SDK_INT < 29) return;
		final SDLActivity a = mSingleton;
		if (a == null) return;
		a.runOnUiThread(new Runnable() {
			@Override
			public void run() {
				List<Rect> l = new ArrayList<Rect>();
				for (int i = 0; i + 3 < r.length; i += 4) l.add(new Rect(r[i], r[i + 1], r[i + 2], r[i + 3]));
				a.getWindow().getDecorView().setSystemGestureExclusionRects(l);
			}
		});
	}

	/* The audio output's own sample rate and frames per buffer (the mixer's fast track takes a stream at those), or nothing. */
	public static int[] audioNative() {
		SDLActivity a = mSingleton;
		AudioManager am = a != null ? (AudioManager) a.getSystemService(Context.AUDIO_SERVICE) : null;
		if (am == null) return new int[0];
		try {
			int rate = Integer.parseInt(am.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE));
			int frames = Integer.parseInt(am.getProperty(AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER));
			return new int[] { rate, frames };
		} catch (Exception e) {
			return new int[0];
		}
	}

	/* Whether the audio output with this id (AAudioStream_getDeviceId: where the game's sound goes) is a Bluetooth one. A
	 * controller connected over Bluetooth is an input device: it is asked about only if the system itself sends the sound to it. */
	public static boolean audioBluetooth(int id) {
		SDLActivity a = mSingleton;
		AudioManager am = a != null ? (AudioManager) a.getSystemService(Context.AUDIO_SERVICE) : null;
		if (am == null || android.os.Build.VERSION.SDK_INT < 23) return false;
		for (android.media.AudioDeviceInfo d : am.getDevices(AudioManager.GET_DEVICES_OUTPUTS)) {
			if (d.getId() != id) continue;
			switch (d.getType()) {
				case 8:    /* TYPE_BLUETOOTH_A2DP */
				case 23:   /* TYPE_HEARING_AID */
				case 26:   /* TYPE_BLE_HEADSET */
				case 27:   /* TYPE_BLE_SPEAKER */
					return true;
				default:
					return false;
			}
		}
		return false;
	}

	/* The system's document picker for the player's own game data: a disc image (a raw .bin, an .iso) or a pack built on a
	 * computer (bustpack obb / pack). The answer comes to nativeGameDataPicked. */
	public static void pickGameData() {
		final SDLActivity a = mSingleton;
		if (a == null) return;
		a.runOnUiThread(new Runnable() {
			@Override
			public void run() {
				Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
				i.addCategory(Intent.CATEGORY_OPENABLE);
				i.setType("*/*");
				try {
					a.startActivityForResult(i, PICK_GAME_DATA);
				} catch (Exception e) {
					nativeGameDataPicked(-1, null);   /* no document picker on this device */
				}
			}
		});
	}

	@Override
	protected void onActivityResult(int requestCode, int resultCode, Intent data) {
		if (requestCode != PICK_GAME_DATA) {
			super.onActivityResult(requestCode, resultCode, data);
			return;
		}
		Uri uri = resultCode == RESULT_OK && data != null ? data.getData() : null;
		int fd = -1;
		String name = null;
		if (uri != null) {
			try {
				ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(uri, "r");
				if (pfd != null) fd = pfd.detachFd();
			} catch (Exception e) {
				fd = -1;
			}
			Cursor c = null;
			try {
				c = getContentResolver().query(uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null);
				if (c != null && c.moveToFirst()) name = c.getString(0);
			} catch (Exception e) {
				name = null;
			} finally {
				if (c != null) c.close();
			}
		}
		nativeGameDataPicked(fd, name);
	}

	/* The app starts again in a new process (the game data imported): the launch intent, then this process ends. */
	public static void restartApp() {
		final SDLActivity a = mSingleton;
		if (a == null) return;
		a.runOnUiThread(new Runnable() {
			@Override
			public void run() {
				Intent i = a.getPackageManager().getLaunchIntentForPackage(a.getPackageName());
				if (i != null) {
					i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
					a.startActivity(i);
				}
				Runtime.getRuntime().exit(0);
			}
		});
	}

	/* The phone's screen in tenths of a millimetre (width, height), from its density: the touch controller's real size. */
	public static int[] screenSize() {
		SDLActivity a = mSingleton;
		if (a == null) return new int[0];
		DisplayMetrics m = new DisplayMetrics();
		a.getWindowManager().getDefaultDisplay().getRealMetrics(m);
		if (m.xdpi <= 0 || m.ydpi <= 0) return new int[0];
		return new int[] { Math.round(m.widthPixels * 254f / m.xdpi), Math.round(m.heightPixels * 254f / m.ydpi) };
	}

	/* The game's picture on the external display: a full-screen surface, at the display mode asked for. */
	static final class GamePresentation extends Presentation implements SurfaceHolder.Callback {
		final int mode;

		GamePresentation(Context outer, Display display, int mode) {
			super(outer, display);
			this.mode = mode;
		}

		@Override
		protected void onCreate(Bundle savedInstanceState) {
			super.onCreate(savedInstanceState);
			SurfaceView v = new SurfaceView(getContext());
			v.getHolder().addCallback(this);
			setContentView(v);
			getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
			if (mode > 0 && Build.VERSION.SDK_INT >= 23) {
				WindowManager.LayoutParams lp = getWindow().getAttributes();
				lp.preferredDisplayModeId = mode;
				getWindow().setAttributes(lp);
			}
		}

		@Override public void surfaceCreated(SurfaceHolder h) { }

		@Override
		public void surfaceChanged(SurfaceHolder h, int format, int width, int height) {
			nativePresentationSurface(h.getSurface(), width, height);
		}

		@Override
		public void surfaceDestroyed(SurfaceHolder h) {
			nativePresentationSurface(null, 0, 0);
		}
	}

	/* Whether the app was stopped since the last call; clears it. */
	public static boolean takeStopped() {
		boolean s = sStopped;
		sStopped = false;
		return s;
	}

	/* A desktop-like window rather than a phone's whole screen: a free-form or split window (multi-window, not
	 * picture-in-picture), a PC-type device (FEATURE_PC, ChromeOS) or Samsung DeX. */
	public static boolean desktopMode() {
		SDLActivity a = mSingleton;
		if (a == null) return false;
		if (Build.VERSION.SDK_INT >= 24 && a.isInMultiWindowMode() && !a.isInPictureInPictureMode()) return true;
		PackageManager pm = a.getPackageManager();
		if (Build.VERSION.SDK_INT >= 27 && pm.hasSystemFeature(PackageManager.FEATURE_PC)) return true;
		if (pm.hasSystemFeature("org.chromium.arc") || pm.hasSystemFeature("org.chromium.arc.device_management")) return true;
		try {   /* Samsung's own Configuration fields (DeX); absent elsewhere */
			Configuration c = a.getResources().getConfiguration();
			Class<?> cc = c.getClass();
			if (cc.getField("semDesktopModeEnabled").getInt(c) == cc.getField("SEM_DESKTOP_MODE_ENABLED").getInt(cc)) return true;
		} catch (Exception e) {
			/* not a Samsung device */
		}
		return false;
	}

	/* A network game kept running in the background, or no longer (null): BustNet.keepRunning. */
	public static void keepRunning(String text) {
		BustNet.keepRunning(text);
	}

	/* Back at the top of the menus: the app goes behind the others, as a root activity does on Back (it keeps running,
	 * stopped, and comes back where it was). */
	public static void moveToBack() {
		final SDLActivity a = mSingleton;
		if (a == null) return;
		a.runOnUiThread(new Runnable() {
			@Override
			public void run() {
				a.moveTaskToBack(true);
			}
		});
	}

	/* The screen's modes for the engine (platform/android.c): width, height and refresh rate (rounded: SDL truncates
	 * 59.86 to 59 and lists one mode) per mode, the sizes turned to the current orientation. Before Android 6.0 the
	 * one current mode. */
	public static int[] displayModes() {
		Display d = mSingleton != null ? mSingleton.getWindowManager().getDefaultDisplay() : null;
		if (d == null) return new int[0];
		Point real = new Point();
		d.getRealSize(real);
		if (Build.VERSION.SDK_INT < 23) return new int[] { real.x, real.y, Math.round(d.getRefreshRate()) };
		Display.Mode[] modes = d.getSupportedModes();
		int[] out = new int[modes.length * 3];
		for (int i = 0; i < modes.length; i++) {
			int w = modes[i].getPhysicalWidth(), h = modes[i].getPhysicalHeight();
			if ((w > h) != (real.x > real.y)) { int t = w; w = h; h = t; }
			out[i * 3] = w;
			out[i * 3 + 1] = h;
			out[i * 3 + 2] = Math.round(modes[i].getRefreshRate());
		}
		return out;
	}
}
