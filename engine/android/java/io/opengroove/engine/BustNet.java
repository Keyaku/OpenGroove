package io.opengroove.engine;

import android.Manifest;
import android.app.Activity;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothClass;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattServer;
import android.bluetooth.BluetoothGattServerCallback;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothServerSocket;
import android.bluetooth.BluetoothSocket;
import android.bluetooth.le.AdvertiseCallback;
import android.bluetooth.le.AdvertiseData;
import android.bluetooth.le.AdvertiseSettings;
import android.bluetooth.le.BluetoothLeAdvertiser;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanRecord;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.location.LocationManager;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.RouteInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import android.os.Parcelable;
import android.os.SystemClock;
import android.util.Log;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.UUID;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;
import org.libsdl.app.SDLActivity;

/* Netplay's Bluetooth and local network on Android (src/net/bt_android.c calls these through JNI; .claude/docs/engine/NETPLAY.md
 * "Bluetooth"). No pairing: the host offers the game, the guest finds it nearby.
 *
 * Hosting: LE where the radio can advertise (an advertisement of the game's service UUID, the player's name in the scan
 * response's service data; a GATT server with the PSM, RX and TX characteristics; an L2CAP channel on Android 10+, its PSM
 * in PSM) and classic RFCOMM (the system publishes the SDP record). Joining: an LE scan filtered on the UUID and a classic
 * inquiry whose phones and computers are asked for their services; connecting over LE reads PSM and opens the channel when
 * both ends have one, else takes the GATT stream (TX's notifications in, RX's writes out), else classic RFCOMM.
 *
 * Whatever carries it, a connection is a Pipe: bytes come into a buffer the game drains each pass, the game's bytes are
 * queued for a thread that sends them. Android 12+ asks the player for the nearby devices permissions, Android 6 to 11 for
 * the location (and its LE scans need Location on). The local network's search needs the Wi-Fi's multicast lock. */
public final class BustNet {
	static final String TAG = "bust";
	static final UUID GAME = UUID.fromString("7a2f3c1e-5b4d-4e8f-9a61-0c2d8b3e4f51");
	static final UUID PSM = UUID.fromString("7a2f3c1f-5b4d-4e8f-9a61-0c2d8b3e4f51");
	static final UUID RX = UUID.fromString("7a2f3c20-5b4d-4e8f-9a61-0c2d8b3e4f51");
	static final UUID TX = UUID.fromString("7a2f3c21-5b4d-4e8f-9a61-0c2d8b3e4f51");
	static final UUID CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
	static final int PERMISSION_REQUEST = 0x4e37;
	static final long GONE_MS = 8000;

	private static volatile String error = "";
	private static volatile boolean failed;
	private static volatile Pipe ready;   /* connected, not yet taken by the game */
	private static volatile String readyWhat = "";
	private static Pipe stream;           /* the game's */
	private static WifiManager.MulticastLock multicast;
	private static WifiManager.WifiLock awake;

	/* ---- a connection's bytes ---- */

	/* Bytes in a ring, filled by one thread, drained by the game's. */
	static final class Ring {
		final byte[] b = new byte[1 << 16];
		int head, count;

		synchronized void put(byte[] v) {
			if (v == null) {
				return;
			}
			for (int i = 0; i < v.length && count < b.length; i++) {
				b[(head + count) % b.length] = v[i];
				count++;
			}
		}

		synchronized int take(byte[] out) {
			int n = Math.min(out.length, count);
			for (int i = 0; i < n; i++) {
				out[i] = b[(head + i) % b.length];
			}
			head = (head + n) % b.length;
			count -= n;
			return n;
		}
	}

	abstract static class Pipe {
		final Ring in = new Ring();
		final ArrayBlockingQueue<byte[]> out = new ArrayBlockingQueue<byte[]>(1024);
		volatile boolean closed;
		Runnable onClose;
		Thread sender;             /* the thread that sends what is queued */

		int drain(byte[] buf) {
			int n = in.take(buf);
			return n == 0 && closed ? -1 : n;
		}

		boolean offer(byte[] b) {
			return !closed && out.offer(b);
		}

		void close() {
			if (closed) {
				return;
			}
			out.offer(new byte[0]);   /* the end: what was queued before it still goes (the session's LEAVE) */
			if (sender != null) {
				try {
					sender.join(500);
					Thread.sleep(150);   /* the stack sends what was written: a socket closed at once drops it */
				} catch (InterruptedException e) {
					/* close anyway */
				}
			}
			closed = true;
			shut();
			if (onClose != null) {
				onClose.run();
			}
		}

		abstract void shut();
	}

	/* An RFCOMM or L2CAP socket: a reader thread, a writer thread. */
	static final class SocketPipe extends Pipe {
		final BluetoothSocket socket;

		SocketPipe(BluetoothSocket s) {
			socket = s;
			new Thread(new Runnable() { public void run() { read(); } }, "BustNet.read").start();
			sender = new Thread(new Runnable() { public void run() { write(); } }, "BustNet.write");
			sender.start();
		}

		private void read() {
			byte[] buf = new byte[4096];
			try {
				InputStream is = socket.getInputStream();
				for (;;) {
					int n = is.read(buf);
					if (n < 0) {
						break;
					}
					byte[] got = new byte[n];
					System.arraycopy(buf, 0, got, 0, n);
					in.put(got);
				}
			} catch (IOException e) {
				/* closed */
			}
			closed = true;
		}

		private void write() {
			try {
				OutputStream os = socket.getOutputStream();
				for (;;) {
					byte[] b = out.take();
					if (b.length == 0) {
						break;
					}
					os.write(b);
				}
			} catch (IOException e) {
				/* closed */
			} catch (InterruptedException e) {
				/* closed */
			}
			closed = true;
		}

		void shut() {
			try {
				socket.close();
			} catch (IOException e) {
				/* gone already */
			}
		}
	}

	/* The GATT stream, either side: what is queued goes out in chunks, one in flight at a time (the next after the stack's
	 * callback: a notification sent, a write done). */
	abstract static class GattPipe extends Pipe {
		final Semaphore sent = new Semaphore(0);
		volatile int mtu = 23;

		void start() {
			sender = new Thread(new Runnable() { public void run() { pump(); } }, "BustNet.gatt");
			sender.start();
		}

		private void pump() {
			try {
				for (;;) {
					byte[] b = out.take();
					if (b.length == 0 || closed) {
						break;
					}
					for (int at = 0; at < b.length && !closed;) {
						int n = Math.min(b.length - at, Math.max(20, Math.min(mtu, 515) - 3));
						byte[] chunk = new byte[n];
						System.arraycopy(b, at, chunk, 0, n);
						sent.drainPermits();
						if (!send(chunk)) {
							Thread.sleep(10);   /* the stack is busy: the same chunk again */
							continue;
						}
						sent.tryAcquire(1, TimeUnit.SECONDS);
						at += n;
					}
				}
			} catch (InterruptedException e) {
				/* closed */
			}
		}

		abstract boolean send(byte[] chunk);
	}

	/* ---- the adapter, the permissions ---- */

	private static Activity activity() {
		return (Activity) SDLActivity.getContext();
	}

	private static Context context() {
		return SDLActivity.getContext();
	}

	private static BluetoothManager manager() {
		Context c = context();
		return c != null ? (BluetoothManager) c.getSystemService(Context.BLUETOOTH_SERVICE) : null;
	}

	private static BluetoothAdapter adapter() {
		BluetoothManager m = manager();
		return m != null ? m.getAdapter() : null;
	}

	private static String[] needed() {
		if (Build.VERSION.SDK_INT >= 31) {
			return new String[] { Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_SCAN,
				Manifest.permission.BLUETOOTH_ADVERTISE };
		}
		if (Build.VERSION.SDK_INT >= 23) {
			return new String[] { Manifest.permission.ACCESS_FINE_LOCATION };
		}
		return new String[0];
	}

	private static boolean granted() {
		Context c = context();
		if (c == null) {
			return false;
		}
		if (Build.VERSION.SDK_INT < 23) {
			return true;
		}
		for (String p : needed()) {
			if (c.checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) {
				return false;
			}
		}
		return true;
	}

	/* 0 no Bluetooth, 1 off, 2 ready, 3 the player's permission needed. */
	public static int btState() {
		BluetoothAdapter a = adapter();
		if (a == null) {
			return 0;
		}
		if (!granted()) {
			return 3;
		}
		try {
			return a.isEnabled() ? 2 : 1;
		} catch (SecurityException e) {
			return 3;
		}
	}

	/* A network game kept running in the background (BustNetService, its notification saying `text`), or no longer (null).
	 * Started from the foreground (a row picked): Android 12+ refuses a foreground service started from the background. */
	public static void keepRunning(String text) {
		Context c = context();
		if (c == null) {
			return;
		}
		Intent i = new Intent(c, BustNetService.class);
		try {
			if (text == null) {
				c.stopService(i);
			} else if (Build.VERSION.SDK_INT >= 26) {
				i.putExtra(BustNetService.TEXT, text);
				c.startForegroundService(i);
			} else {
				i.putExtra(BustNetService.TEXT, text);
				c.startService(i);
			}
		} catch (RuntimeException e) {
			Log.w(TAG, "net: the game cannot be kept running in the background: " + e);
		}
	}

	/* Asks the player for what Bluetooth needs here; the answer shows in btState. */
	public static void btAsk() {
		final Activity act = activity();
		if (act == null || Build.VERSION.SDK_INT < 23 || granted()) {
			return;
		}
		act.runOnUiThread(new Runnable() {
			public void run() {
				act.requestPermissions(needed(), PERMISSION_REQUEST);
			}
		});
	}

	private static String nameOf(BluetoothDevice d) {
		try {
			String n = d.getName();
			return n != null ? n : d.getAddress();
		} catch (SecurityException e) {
			return d.getAddress();
		}
	}

	/* ---- hosting ---- */

	private static volatile boolean hosting;
	private static String hostName = "";
	private static BluetoothServerSocket rfcommServer, l2capServer;
	private static BluetoothGattServer gattServer;
	private static BluetoothGattCharacteristic txChar;
	private static volatile int psm;
	private static AdvertiseCallback advertising;
	private static volatile ServerPipe serverPipe;

	/* The host's GATT stream: RX's writes in, TX's notifications out to the one subscriber. */
	static final class ServerPipe extends GattPipe {
		final BluetoothDevice device;

		ServerPipe(BluetoothDevice d) {
			device = d;
			start();
		}

		boolean send(byte[] chunk) {
			BluetoothGattServer g = gattServer;
			BluetoothGattCharacteristic c = txChar;
			if (g == null || c == null) {
				closed = true;
				return true;
			}
			try {
				synchronized (c) {
					c.setValue(chunk);
					return g.notifyCharacteristicChanged(device, c, false);
				}
			} catch (SecurityException e) {
				closed = true;
				return true;
			}
		}

		void shut() {
			serverPipe = null;
			if (!hosting) {
				closeGattServer();
			}
		}
	}

	private static void accepting(final BluetoothServerSocket server, final String prefix) {
		new Thread(new Runnable() {
			public void run() {
				try {
					BluetoothSocket got = server.accept();
					if (!hosting || ready != null) {
						got.close();
						return;
					}
					readyWhat = prefix + nameOf(got.getRemoteDevice());
					ready = new SocketPipe(got);
				} catch (IOException e) {
					/* closed by btHostStop */
				}
			}
		}, "BustNet.accept").start();
	}

	private static final BluetoothGattServerCallback serverCallback = new BluetoothGattServerCallback() {
		@Override
		public void onConnectionStateChange(BluetoothDevice device, int status, int state) {
			ServerPipe p = serverPipe;
			if (state == BluetoothProfile.STATE_DISCONNECTED && p != null && p.device.equals(device)) {
				p.closed = true;
			}
		}

		@Override
		public void onCharacteristicReadRequest(BluetoothDevice device, int id, int offset, BluetoothGattCharacteristic c) {
			BluetoothGattServer g = gattServer;
			if (g == null) {
				return;
			}
			try {
				if (PSM.equals(c.getUuid())) {
					byte[] v = { (byte) (psm & 0xff), (byte) (psm >> 8) };
					byte[] part = new byte[Math.max(0, v.length - offset)];
					System.arraycopy(v, Math.min(offset, v.length), part, 0, part.length);
					g.sendResponse(device, id, BluetoothGatt.GATT_SUCCESS, offset, part);
				} else {
					g.sendResponse(device, id, BluetoothGatt.GATT_READ_NOT_PERMITTED, offset, null);
				}
			} catch (SecurityException e) {
				/* the permission went */
			}
		}

		@Override
		public void onCharacteristicWriteRequest(BluetoothDevice device, int id, BluetoothGattCharacteristic c, boolean prepared,
			boolean response, int offset, byte[] value) {
			ServerPipe p = serverPipe;
			if (RX.equals(c.getUuid()) && p != null && p.device.equals(device)) {
				p.in.put(value);
			}
			BluetoothGattServer g = gattServer;
			if (response && g != null) {
				try {
					g.sendResponse(device, id, BluetoothGatt.GATT_SUCCESS, offset, null);
				} catch (SecurityException e) {
					/* the permission went */
				}
			}
		}

		@Override
		public void onDescriptorWriteRequest(BluetoothDevice device, int id, BluetoothGattDescriptor d, boolean prepared,
			boolean response, int offset, byte[] value) {
			if (CCCD.equals(d.getUuid()) && TX.equals(d.getCharacteristic().getUuid()) && value != null && value.length >= 1
				&& (value[0] & 1) != 0 && hosting && ready == null && serverPipe == null) {
				ServerPipe p = new ServerPipe(device);
				serverPipe = p;
				readyWhat = "Bluetooth LE " + nameOf(device) + " (GATT)";
				ready = p;
			}
			BluetoothGattServer g = gattServer;
			if (response && g != null) {
				try {
					g.sendResponse(device, id, BluetoothGatt.GATT_SUCCESS, offset, null);
				} catch (SecurityException e) {
					/* the permission went */
				}
			}
		}

		@Override
		public void onMtuChanged(BluetoothDevice device, int mtu) {
			ServerPipe p = serverPipe;
			if (p != null && p.device.equals(device)) {
				p.mtu = mtu;
			}
		}

		@Override
		public void onNotificationSent(BluetoothDevice device, int status) {
			ServerPipe p = serverPipe;
			if (p != null) {
				p.sent.release();
			}
		}
	};

	private static boolean openGattServer() {
		BluetoothManager m = manager();
		if (m == null) {
			return false;
		}
		try {
			gattServer = m.openGattServer(context(), serverCallback);
		} catch (SecurityException e) {
			gattServer = null;
		}
		if (gattServer == null) {
			return false;
		}
		BluetoothGattService svc = new BluetoothGattService(GAME, BluetoothGattService.SERVICE_TYPE_PRIMARY);
		BluetoothGattCharacteristic p = new BluetoothGattCharacteristic(PSM, BluetoothGattCharacteristic.PROPERTY_READ,
			BluetoothGattCharacteristic.PERMISSION_READ);
		BluetoothGattCharacteristic rx = new BluetoothGattCharacteristic(RX, BluetoothGattCharacteristic.PROPERTY_WRITE
			| BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE, BluetoothGattCharacteristic.PERMISSION_WRITE);
		txChar = new BluetoothGattCharacteristic(TX, BluetoothGattCharacteristic.PROPERTY_NOTIFY, BluetoothGattCharacteristic.PERMISSION_READ);
		txChar.addDescriptor(new BluetoothGattDescriptor(CCCD, BluetoothGattDescriptor.PERMISSION_READ | BluetoothGattDescriptor.PERMISSION_WRITE));
		svc.addCharacteristic(p);
		svc.addCharacteristic(rx);
		svc.addCharacteristic(txChar);
		try {
			return gattServer.addService(svc);
		} catch (SecurityException e) {
			return false;
		}
	}

	private static void closeGattServer() {
		BluetoothGattServer g = gattServer;
		gattServer = null;
		txChar = null;
		if (g != null) {
			try {
				g.close();
			} catch (SecurityException e) {
				/* gone */
			}
		}
	}

	/* The player's name in at most 13 bytes of UTF-8 (the scan response's room after the service data's 128-bit UUID). */
	private static byte[] shortName(String name) {
		byte[] b = name.getBytes(StandardCharsets.UTF_8);
		int n = Math.min(b.length, 13);
		while (n > 0 && n < b.length && (b[n] & 0xc0) == 0x80) {
			n--;   /* not inside a character */
		}
		byte[] out = new byte[n];
		System.arraycopy(b, 0, out, 0, n);
		return out;
	}

	private static boolean advertise(BluetoothLeAdvertiser adv, String name) {
		AdvertiseSettings s = new AdvertiseSettings.Builder().setAdvertiseMode(AdvertiseSettings.ADVERTISE_MODE_LOW_LATENCY)
			.setConnectable(true).setTimeout(0).setTxPowerLevel(AdvertiseSettings.ADVERTISE_TX_POWER_HIGH).build();
		AdvertiseData data = new AdvertiseData.Builder().setIncludeDeviceName(false).addServiceUuid(new ParcelUuid(GAME)).build();
		AdvertiseData resp = new AdvertiseData.Builder().setIncludeDeviceName(false).addServiceData(new ParcelUuid(GAME), shortName(name)).build();
		advertising = new AdvertiseCallback() {
			@Override
			public void onStartFailure(int code) {
				Log.w(TAG, "net: the LE advertisement did not start (" + code + ")");
			}
		};
		try {
			adv.startAdvertising(s, data, resp, advertising);
			return true;
		} catch (SecurityException e) {
			advertising = null;
			return false;
		}
	}

	/* Offers the game under the player's name; false and btError when it cannot. */
	public static boolean btHost(String name) {
		btHostStop();
		BluetoothAdapter a = adapter();
		if (a == null) {
			error = "no Bluetooth";
			return false;
		}
		hostName = name != null && name.length() > 0 ? name : "PLAYER";
		hosting = true;
		boolean le = false, classic = false;
		try {
			rfcommServer = a.listenUsingInsecureRfcommWithServiceRecord("OpenGroove", GAME);
			accepting(rfcommServer, "Bluetooth ");
			classic = true;
		} catch (IOException e) {
			Log.w(TAG, "net: no classic service: " + e.getMessage());
		} catch (SecurityException e) {
			error = "no permission";
		}
		BluetoothLeAdvertiser adv = null;
		try {
			adv = a.getBluetoothLeAdvertiser();
		} catch (SecurityException e) {
			adv = null;
		}
		if (adv != null) {
			psm = 0;
			if (Build.VERSION.SDK_INT >= 29) {
				try {
					l2capServer = a.listenUsingInsecureL2capChannel();
					psm = l2capServer.getPsm();
					accepting(l2capServer, "Bluetooth LE ");
				} catch (IOException e) {
					Log.w(TAG, "net: no LE channel: " + e.getMessage());
				} catch (SecurityException e) {
					Log.w(TAG, "net: no LE channel: no permission");
				}
			}
			le = openGattServer() && advertise(adv, hostName);
		}
		Log.i(TAG, "net: offering the game over Bluetooth" + (le ? " LE (PSM " + psm + ")" : "") + (classic ? " and classic" : "") + " as " + hostName);
		if (!le && !classic) {
			hosting = false;
			if (error.length() == 0) {
				error = "this device can offer no Bluetooth service";
			}
			return false;
		}
		return true;
	}

	public static void btHostStop() {
		hosting = false;
		BluetoothAdapter a = adapter();
		if (advertising != null && a != null) {
			try {
				BluetoothLeAdvertiser adv = a.getBluetoothLeAdvertiser();
				if (adv != null) {
					adv.stopAdvertising(advertising);
				}
			} catch (SecurityException e) {
				/* gone */
			}
			advertising = null;
		}
		for (BluetoothServerSocket s : new BluetoothServerSocket[] { rfcommServer, l2capServer }) {
			if (s != null) {
				try {
					s.close();
				} catch (IOException e) {
					/* closed */
				}
			}
		}
		rfcommServer = l2capServer = null;
		if (serverPipe == null) {
			closeGattServer();   /* a GATT stream under way keeps it until it closes */
		}
	}

	/* ---- searching ---- */

	static final class Seen {
		String name, address;
		boolean le, classic;
		int rssi;
		long at;
	}

	private static final HashMap<String, Seen> seen = new HashMap<String, Seen>();
	private static final HashMap<String, Integer> inquiryRssi = new HashMap<String, Integer>();
	private static BluetoothLeScanner scanner;
	private static ScanCallback scanning;
	private static BroadcastReceiver inquiry;
	private static volatile boolean searching;
	private static boolean heardAnyLe;
	private static final java.util.HashSet<String> heardLeAll = new java.util.HashSet<String>();   /* every LE device the search heard */
	private static int heardGame;            /* of them, those offering the game */
	private static final long TALLY_EVERY_MS = 5000;
	private static final Handler main = new Handler(Looper.getMainLooper());
	private static final long INQUIRY_AFTER_MS = 8000;

	/* An LE scan, unfiltered (the UUID checked in heardLe); restarted after an inquiry (a controller may stop it for one). */
	private static void scanLe(BluetoothAdapter a) {
		try {
			if (scanner != null && scanning != null) {
				scanner.stopScan(scanning);
			}
			scanner = a.getBluetoothLeScanner();
			if (scanner != null && scanning != null) {
				ScanSettings s = new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build();
				scanner.startScan(new ArrayList<ScanFilter>(), s, scanning);
			}
		} catch (SecurityException e) {
			error = "no permission";
		} catch (IllegalStateException e) {
			/* Bluetooth went off */
		}
	}

	/* What the search hears, in the log every few seconds (a search finding nothing: no radio, or the host out of reach). */
	private static final Runnable tally = new Runnable() {
		public void run() {
			if (!searching) {
				return;
			}
			int all, game;
			synchronized (seen) {
				all = heardLeAll.size();
				game = heardGame;
			}
			Log.i(TAG, "net: the search hears " + all + " LE devices, " + game + " offering the game");
			main.postDelayed(this, TALLY_EVERY_MS);
		}
	};

	/* No LE device yet after a while: one classic inquiry (many controllers do no LE scan during one), then LE again. */
	private static final Runnable inquire = new Runnable() {
		public void run() {
			BluetoothAdapter a = adapter();
			boolean le;
			synchronized (seen) {
				le = heardAnyLe;
			}
			if (!searching || a == null) {
				return;
			}
			if (le) {
				main.postDelayed(this, INQUIRY_AFTER_MS);
				return;
			}
			try {
				a.startDiscovery();
			} catch (SecurityException e) {
				/* no permission */
			}
		}
	};

	private static void heard(String address, String name, boolean le, int rssi) {
		synchronized (seen) {
			Seen s = seen.get(address);
			if (s == null) {
				s = new Seen();
				s.address = address;
				seen.put(address, s);
			}
			if (name != null && name.length() > 0 && (le || s.name == null)) {
				s.name = name;
			}
			s.le |= le;
			s.classic |= !le;
			s.rssi = rssi;
			s.at = SystemClock.elapsedRealtime();
		}
	}

	private static void heardLe(ScanResult r) {
		String name = null;
		ScanRecord rec = r.getScanRecord();
		List<ParcelUuid> uuids = rec != null ? rec.getServiceUuids() : null;
		boolean game = uuids != null && uuids.contains(new ParcelUuid(GAME));
		synchronized (seen) {
			if (heardLeAll.add(r.getDevice().getAddress()) && game) {
				heardGame++;
			}
		}
		if (!game) {
			return;   /* filtered here: some controllers refuse a hardware filter on a 128-bit UUID */
		}
		synchronized (seen) {
			heardAnyLe = true;
		}
		if (rec != null) {
			byte[] sd = rec.getServiceData(new ParcelUuid(GAME));
			if (sd != null && sd.length > 0) {
				name = new String(sd, StandardCharsets.UTF_8);
			} else if (rec.getDeviceName() != null) {
				name = rec.getDeviceName();
			}
		}
		heard(r.getDevice().getAddress(), name != null ? name : nameOf(r.getDevice()), true, r.getRssi());
	}

	/* The game's UUID among a device's services (Android before 6.0.1 gave SDP's UUIDs byte-reversed). */
	private static boolean offers(Parcelable[] uuids) {
		if (uuids == null) {
			return false;
		}
		UUID reversed = new UUID(Long.reverseBytes(GAME.getLeastSignificantBits()), Long.reverseBytes(GAME.getMostSignificantBits()));
		for (Parcelable p : uuids) {
			UUID u = ((ParcelUuid) p).getUuid();
			if (GAME.equals(u) || reversed.equals(u)) {
				return true;
			}
		}
		return false;
	}

	private static boolean locationOn() {
		if (Build.VERSION.SDK_INT < 23 || Build.VERSION.SDK_INT >= 31) {
			return true;   /* before 6, and with the nearby devices permissions, scans need no location */
		}
		LocationManager lm = (LocationManager) context().getSystemService(Context.LOCATION_SERVICE);
		if (lm == null) {
			return true;
		}
		if (Build.VERSION.SDK_INT >= 28) {
			return lm.isLocationEnabled();
		}
		return lm.isProviderEnabled(LocationManager.GPS_PROVIDER) || lm.isProviderEnabled(LocationManager.NETWORK_PROVIDER);
	}

	/* Looks for nearby devices offering the game; false and btError when it cannot. */
	public static boolean btScanStart() {
		btScanStop();
		final BluetoothAdapter a = adapter();
		Context c = context();
		if (a == null || c == null) {
			error = "no Bluetooth";
			return false;
		}
		if (!locationOn()) {
			error = "turn Location on to find nearby devices";
			return false;
		}
		synchronized (seen) {
			seen.clear();
			heardAnyLe = false;
			heardLeAll.clear();
			heardGame = 0;
		}
		boolean any = false;
		try {
			scanner = a.getBluetoothLeScanner();
			if (scanner != null) {
				scanning = new ScanCallback() {
					@Override
					public void onScanResult(int type, ScanResult r) {
						heardLe(r);
					}

					@Override
					public void onBatchScanResults(List<ScanResult> rs) {
						for (ScanResult r : rs) {
							heardLe(r);
						}
					}

					@Override
					public void onScanFailed(int code) {
						Log.w(TAG, "net: the LE scan failed (" + code + ")");
					}
				};
				scanLe(a);
				any = true;
			}
		} catch (SecurityException e) {
			error = "no permission";
		}
		/* classic: an inquiry, its phones and computers asked for their services (SDP), again when it ends */
		inquiry = new BroadcastReceiver() {
			@Override
			public void onReceive(Context ctx, Intent intent) {
				try {
					String act = intent.getAction();
					BluetoothDevice d = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
					if (BluetoothDevice.ACTION_FOUND.equals(act) && d != null) {
						BluetoothClass k = intent.getParcelableExtra(BluetoothDevice.EXTRA_CLASS);
						int major = k != null ? k.getMajorDeviceClass() : -1;
						if (d.getType() != BluetoothDevice.DEVICE_TYPE_LE && (major == BluetoothClass.Device.Major.PHONE
							|| major == BluetoothClass.Device.Major.COMPUTER)) {
							synchronized (inquiryRssi) {
								inquiryRssi.put(d.getAddress(), (int) intent.getShortExtra(BluetoothDevice.EXTRA_RSSI, (short) 0));
							}
							d.fetchUuidsWithSdp();
						}
					} else if (BluetoothDevice.ACTION_UUID.equals(act) && d != null) {
						if (offers(intent.getParcelableArrayExtra(BluetoothDevice.EXTRA_UUID))) {
							Integer rssi;
							synchronized (inquiryRssi) {
								rssi = inquiryRssi.get(d.getAddress());
							}
							heard(d.getAddress(), nameOf(d), false, rssi != null ? rssi : 0);
						}
					} else if (BluetoothAdapter.ACTION_DISCOVERY_FINISHED.equals(act) && searching) {
						scanLe(a);   /* LE again, the inquiry over; another inquiry later if LE still hears nobody */
						main.postDelayed(inquire, INQUIRY_AFTER_MS);
					}
				} catch (SecurityException e) {
					/* the permission went */
				}
			}
		};
		IntentFilter f = new IntentFilter();
		f.addAction(BluetoothDevice.ACTION_FOUND);
		f.addAction(BluetoothDevice.ACTION_UUID);
		f.addAction(BluetoothAdapter.ACTION_DISCOVERY_FINISHED);
		try {
			c.registerReceiver(inquiry, f);
			any = true;
		} catch (SecurityException e) {
			error = "no permission";
		}
		searching = any;
		main.postDelayed(inquire, scanner != null ? INQUIRY_AFTER_MS : 0);
		main.postDelayed(tally, TALLY_EVERY_MS);
		if (!any && error.length() == 0) {
			error = "this device cannot search for others";
		}
		return any;
	}

	/* The devices heard lately, each "name\taddress\tflags\trssi" (flags: 1 LE, 2 classic). */
	public static String[] btNearby() {
		ArrayList<String> out = new ArrayList<String>();
		long now = SystemClock.elapsedRealtime();
		synchronized (seen) {
			for (Seen s : seen.values()) {
				if (now - s.at <= GONE_MS) {
					out.add((s.name != null ? s.name : s.address).replace('\t', ' ') + "\t" + s.address + "\t" + ((s.le ? 1 : 0) | (s.classic ? 2 : 0)) + "\t" + s.rssi);
				}
			}
		}
		return out.toArray(new String[0]);
	}

	public static void btScanStop() {
		searching = false;
		main.removeCallbacks(inquire);
		main.removeCallbacks(tally);
		BluetoothAdapter a = adapter();
		try {
			if (scanner != null && scanning != null) {
				scanner.stopScan(scanning);
			}
			if (a != null) {
				a.cancelDiscovery();
			}
		} catch (SecurityException e) {
			/* the permission went */
		} catch (IllegalStateException e) {
			/* Bluetooth went off */
		}
		scanner = null;
		scanning = null;
		Context c = context();
		if (inquiry != null && c != null) {
			try {
				c.unregisterReceiver(inquiry);
			} catch (IllegalArgumentException e) {
				/* not registered */
			}
		}
		inquiry = null;
	}

	/* ---- joining ---- */

	private static BluetoothGatt client;
	private static volatile ClientPipe clientPipe;
	private static volatile int clientMtu = 23;
	private static BluetoothGattCharacteristic rxChar, txRemote;
	private static String joinName = "";
	private static boolean joinClassic;
	private static BluetoothDevice joinDevice;

	/* The guest's GATT stream: TX's notifications in, RX's writes out. */
	static final class ClientPipe extends GattPipe {
		ClientPipe(int m) {
			mtu = m;
			start();
		}

		boolean send(byte[] chunk) {
			BluetoothGatt g = client;
			BluetoothGattCharacteristic c = rxChar;
			if (g == null || c == null) {
				closed = true;
				return true;
			}
			try {
				synchronized (c) {
					c.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE);
					c.setValue(chunk);
					return g.writeCharacteristic(c);
				}
			} catch (SecurityException e) {
				closed = true;
				return true;
			}
		}

		void shut() {
			clientPipe = null;
			closeClient();
		}
	}

	private static void closeClient() {
		BluetoothGatt g = client;
		client = null;
		if (g != null) {
			try {
				g.disconnect();
				g.close();
			} catch (SecurityException e) {
				/* gone */
			}
		}
	}

	private static void fail(String why) {
		if (ready != null || failed) {
			return;
		}
		if (joinClassic && joinDevice != null) {
			Log.i(TAG, "net: over LE: " + why + "; classic instead");
			BluetoothDevice d = joinDevice;
			joinClassic = false;
			closeClient();
			connectClassic(d);
			return;
		}
		closeClient();
		error = why;
		failed = true;
	}

	private static void gattStream(BluetoothGatt g) {
		try {
			if (txRemote == null || rxChar == null) {
				fail("the device does not offer the game over LE");
				return;
			}
			g.setCharacteristicNotification(txRemote, true);
			BluetoothGattDescriptor d = txRemote.getDescriptor(CCCD);
			if (d == null) {
				fail("the device's GATT stream has no notifications");
				return;
			}
			d.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
			if (!g.writeDescriptor(d)) {
				fail("the device's GATT stream did not open");
			}
		} catch (SecurityException e) {
			fail("no permission");
		}
	}

	private static void channel(final BluetoothDevice d, final int psm) {
		new Thread(new Runnable() {
			public void run() {
				try {
					BluetoothSocket s = d.createInsecureL2capChannel(psm);
					s.connect();
					SocketPipe p = new SocketPipe(s);
					p.onClose = new Runnable() { public void run() { closeClient(); } };
					readyWhat = "Bluetooth LE " + joinName;
					ready = p;
				} catch (IOException e) {
					Log.i(TAG, "net: the LE channel did not open (" + e.getMessage() + "): the GATT stream instead");
					BluetoothGatt g = client;
					if (g != null) {
						gattStream(g);
					} else {
						fail("the device went");
					}
				} catch (SecurityException e) {
					fail("no permission");
				}
			}
		}, "BustNet.channel").start();
	}

	private static final BluetoothGattCallback clientCallback = new BluetoothGattCallback() {
		@Override
		public void onConnectionStateChange(BluetoothGatt g, int status, int state) {
			try {
				if (state == BluetoothProfile.STATE_CONNECTED) {
					if (!g.requestMtu(517)) {
						g.discoverServices();
					}
				} else if (state == BluetoothProfile.STATE_DISCONNECTED) {
					ClientPipe p = clientPipe;
					if (p != null) {
						p.closed = true;
					} else {
						fail("the device did not answer");
					}
				}
			} catch (SecurityException e) {
				fail("no permission");
			}
		}

		@Override
		public void onMtuChanged(BluetoothGatt g, int mtu, int status) {
			clientMtu = mtu;
			try {
				g.discoverServices();
			} catch (SecurityException e) {
				fail("no permission");
			}
		}

		@Override
		public void onServicesDiscovered(BluetoothGatt g, int status) {
			BluetoothGattService svc = g.getService(GAME);
			if (svc == null) {
				fail("the device does not offer the game over LE");
				return;
			}
			rxChar = svc.getCharacteristic(RX);
			txRemote = svc.getCharacteristic(TX);
			BluetoothGattCharacteristic p = svc.getCharacteristic(PSM);
			try {
				if (p == null || Build.VERSION.SDK_INT < 29 || !g.readCharacteristic(p)) {
					gattStream(g);
				}
			} catch (SecurityException e) {
				fail("no permission");
			}
		}

		@Override
		public void onCharacteristicRead(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
			byte[] v = c.getValue();
			int p = status == BluetoothGatt.GATT_SUCCESS && v != null && v.length >= 2 ? (v[0] & 0xff) | (v[1] & 0xff) << 8 : 0;
			if (p > 0 && joinDevice != null) {
				channel(joinDevice, p);
			} else {
				gattStream(g);
			}
		}

		@Override
		public void onDescriptorWrite(BluetoothGatt g, BluetoothGattDescriptor d, int status) {
			if (status != BluetoothGatt.GATT_SUCCESS) {
				fail("the device's GATT stream did not open");
				return;
			}
			ClientPipe p = new ClientPipe(clientMtu);
			clientPipe = p;
			readyWhat = "Bluetooth LE " + joinName + " (GATT)";
			ready = p;
		}

		@Override
		public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c) {
			ClientPipe p = clientPipe;
			if (p != null && TX.equals(c.getUuid())) {
				p.in.put(c.getValue());
			}
		}

		@Override
		public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
			ClientPipe p = clientPipe;
			if (p != null) {
				p.sent.release();
			}
		}
	};

	private static void connectClassic(final BluetoothDevice d) {
		new Thread(new Runnable() {
			public void run() {
				try {
					BluetoothSocket s = d.createInsecureRfcommSocketToServiceRecord(GAME);
					s.connect();
					readyWhat = "Bluetooth " + joinName;
					ready = new SocketPipe(s);
				} catch (IOException e) {
					error = e.getMessage() != null ? e.getMessage() : "the device does not answer";
					failed = true;
				} catch (SecurityException e) {
					error = "no permission";
					failed = true;
				}
			}
		}, "BustNet.connect").start();
	}

	/* Connects to a nearby device (flags: 1 heard over LE, 2 by an inquiry); btTake gives the stream, btFailed says it failed. */
	public static boolean btConnect(String address, int flags) {
		BluetoothAdapter a = adapter();
		Context c = context();
		if (a == null || c == null) {
			error = "no Bluetooth";
			return false;
		}
		failed = false;
		error = "";
		closeClient();
		try {
			joinDevice = a.getRemoteDevice(address);
		} catch (IllegalArgumentException e) {
			error = "no such device";
			return false;
		}
		joinName = nameOf(joinDevice);
		synchronized (seen) {
			Seen s = seen.get(address);
			if (s != null && s.name != null) {
				joinName = s.name;
			}
		}
		joinClassic = (flags & 2) != 0;
		try {
			a.cancelDiscovery();   /* a search slows a connection down */
			if ((flags & 1) == 0) {
				connectClassic(joinDevice);
				return true;
			}
			clientMtu = 23;
			client = Build.VERSION.SDK_INT >= 23 ? joinDevice.connectGatt(c, false, clientCallback, BluetoothDevice.TRANSPORT_LE)
				: joinDevice.connectGatt(c, false, clientCallback);
			if (client == null) {
				fail("the device did not answer");
			}
			return true;
		} catch (SecurityException e) {
			error = "no permission";
			return false;
		}
	}

	public static void btConnectCancel() {
		closeClient();
	}

	public static boolean btFailed() {
		boolean f = failed;
		failed = false;
		return f;
	}

	public static String btError() {
		return error;
	}

	/* The connection as the game's stream (one at a time): its description, null when none is ready. */
	public static String btTake() {
		Pipe p = ready;
		if (p == null) {
			return null;
		}
		ready = null;
		if (stream != null && stream != p) {
			stream.close();
		}
		stream = p;
		return readyWhat;
	}

	/* The stream: what has come (the bytes, 0 none, -1 closed), what to send (queued: the bytes taken, -1 closed), its end. */
	public static int streamRead(byte[] buf) {
		Pipe s = stream;
		return s != null ? s.drain(buf) : -1;
	}

	public static int streamWrite(byte[] buf, int len) {
		Pipe s = stream;
		if (s == null || s.closed) {
			return -1;
		}
		byte[] copy = new byte[len];
		System.arraycopy(buf, 0, copy, 0, len);
		return s.offer(copy) ? len : 0;
	}

	public static void streamClose() {
		if (stream != null) {
			stream.close();
			stream = null;
		}
	}

	/* The local network's search: the Wi-Fi's multicast lock on (broadcasts are received while the radio dozes) or off. */
	public static void multicast(boolean on) {
		Context c = context();
		if (c == null) {
			return;
		}
		if (on && multicast == null) {
			WifiManager w = (WifiManager) c.getApplicationContext().getSystemService(Context.WIFI_SERVICE);
			if (w != null) {
				multicast = w.createMulticastLock("OpenGroove");
				multicast.setReferenceCounted(false);
				multicast.acquire();
			}
		} else if (!on && multicast != null) {
			multicast.release();
			multicast = null;
		}
	}

	/* A network session: the Wi-Fi kept awake (its power saving holds datagrams back for tenths of a second, at times for
	 * seconds) or left to doze. Android 10+ has a lock for it that counts while the game is in front; before, the high
	 * performance one. */
	public static void wifiAwake(boolean on) {
		Context c = context();
		if (c == null) {
			return;
		}
		if (on && awake == null) {
			WifiManager w = (WifiManager) c.getApplicationContext().getSystemService(Context.WIFI_SERVICE);
			if (w != null) {
				awake = w.createWifiLock(Build.VERSION.SDK_INT >= 29 ? WifiManager.WIFI_MODE_FULL_LOW_LATENCY : WifiManager.WIFI_MODE_FULL_HIGH_PERF, "OpenGroove");
				awake.setReferenceCounted(false);
				awake.acquire();
			}
		} else if (!on && awake != null) {
			awake.release();
			awake = null;
		}
	}

	/* The router's IPv4 address on the network in use ("" none): where a port mapping is asked for. */
	public static String gateway() {
		Context c = context();
		if (c == null || Build.VERSION.SDK_INT < 23) {
			return "";
		}
		ConnectivityManager cm = (ConnectivityManager) c.getSystemService(Context.CONNECTIVITY_SERVICE);
		LinkProperties p = cm == null ? null : cm.getLinkProperties(cm.getActiveNetwork());
		if (p != null) {
			for (RouteInfo r : p.getRoutes()) {
				if (r.isDefaultRoute() && r.getGateway() instanceof java.net.Inet4Address && !r.getGateway().isAnyLocalAddress()) {
					return r.getGateway().getHostAddress();
				}
			}
		}
		return "";
	}
}
