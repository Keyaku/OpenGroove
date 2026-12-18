package io.opengroove.engine;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.util.Log;

/* A network game kept running while the app is in the background: a foreground service (type connectedDevice) with its
 * notification, started by BustNet.keepRunning while a session, a host, a search or a room is on, stopped when none is.
 * Without it Android freezes the app's process a minute or so after it leaves the screen, and its links and searches with
 * it. The engine's own loop is held by SDL meanwhile; a thread of the engine's pumps the network (platform/sdl.c). */
public final class BustNetService extends Service {
	static final String TEXT = "text";
	private static final String CHANNEL = "netplay";
	private static final int ID = 0x4e38;

	@Override
	public int onStartCommand(Intent intent, int flags, int startId) {
		String text = intent != null ? intent.getStringExtra(TEXT) : null;
		try {
			Notification n = notification(text != null ? text : "");
			if (Build.VERSION.SDK_INT >= 29) {
				startForeground(ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
			} else {
				startForeground(ID, n);
			}
		} catch (RuntimeException e) {
			Log.w("bust", "net: the game cannot be kept running in the background: " + e);
			stopSelf();
		}
		return START_NOT_STICKY;
	}

	private Notification notification(String text) {
		CharSequence label = getApplicationInfo().loadLabel(getPackageManager());
		Notification.Builder b;
		if (Build.VERSION.SDK_INT >= 26) {
			NotificationManager nm = (NotificationManager)getSystemService(NOTIFICATION_SERVICE);
			if (nm != null && nm.getNotificationChannel(CHANNEL) == null) {
				nm.createNotificationChannel(new NotificationChannel(CHANNEL, label, NotificationManager.IMPORTANCE_LOW));
			}
			b = new Notification.Builder(this, CHANNEL);
		} else {
			b = new Notification.Builder(this);
		}
		Intent open = new Intent(this, BustActivity.class);
		open.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
		PendingIntent pi = PendingIntent.getActivity(this, 0, open, Build.VERSION.SDK_INT >= 23 ? PendingIntent.FLAG_IMMUTABLE : 0);
		b.setSmallIcon(getApplicationInfo().icon)
			.setContentTitle(label)
			.setContentText(text)
			.setContentIntent(pi)
			.setOngoing(true);
		if (Build.VERSION.SDK_INT >= 21) {
			b.setCategory(Notification.CATEGORY_SERVICE);
		}
		return b.build();
	}

	/* the app swiped away: nothing left to keep */
	@Override
	public void onTaskRemoved(Intent rootIntent) {
		stopSelf();
	}

	@Override
	public IBinder onBind(Intent intent) {
		return null;
	}
}
