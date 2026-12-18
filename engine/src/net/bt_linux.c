/* bt_linux.c — Bluetooth for netplay on Linux: BlueZ over D-Bus (net/dbus.h) and the kernel's L2CAP sockets.
 *
 * Hosting offers every way at once. LE: an L2CAP connection-oriented channel listening on a PSM the kernel picks; a GATT
 * application (org.bluez.GattManager1.RegisterApplication) serving the game's service with its PSM, RX and TX
 * characteristics; an advertisement (org.bluez.LEAdvertisingManager1.RegisterAdvertisement) of the service UUID and the
 * player's name. Classic: a profile for the UUID (org.bluez.ProfileManager1.RegisterProfile: bluetoothd listens on an
 * RFCOMM channel, publishes the SDP record and hands each connection's socket to the profile's object), the adapter made
 * discoverable while hosting. The guest's link is the first that comes: a channel accepted, a classic socket handed over,
 * or a GATT client that subscribed to TX (its bytes then come as RX writes and go as TX notifications, PropertiesChanged).
 *
 * Joining: a discovery filtered on the UUID (SetDiscoveryFilter, StartDiscovery) lists the devices whose advertisement or
 * inquiry answer carries it. Connecting to one found over LE: org.bluez.Device1.Connect, the services resolved, PSM read;
 * a PSM opens the channel (a SEQPACKET socket to the device's address and type), none takes the GATT stream (AcquireNotify
 * on TX, AcquireWrite on RX: two sockets of packets). A device found by its inquiry answer: Device1.ConnectProfile, the
 * socket handed over as when hosting. No libbluetooth, no libdbus. .claude/docs/engine/NETPLAY.md "Bluetooth".
 */
#include "bt.h"

#if BUST_BT_BLUEZ

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <sys/socket.h>
#include <unistd.h>

#include "dbus.h"
#include "stream_link.h"

#define PROFILE_PATH "/io/opengroove/netplay"
#define ADV_PATH     "/io/opengroove/adv"
#define APP_PATH     "/io/opengroove/gatt"
#define SVC_PATH     APP_PATH "/service0"
#define PSM_PATH     SVC_PATH "/char0"
#define RX_PATH      SVC_PATH "/char1"
#define TX_PATH      SVC_PATH "/char2"

/* The kernel's Bluetooth socket ABI (linux/bluetooth.h, net/bluetooth/l2cap.h), stable. */
enum {
	BT_AF = 31,                /* AF_BLUETOOTH */
	BT_L2CAP = 0,              /* BTPROTO_L2CAP */
	BT_SOL = 274,              /* SOL_BLUETOOTH */
	BT_OPT_SNDMTU = 12,
	BT_OPT_RCVMTU = 13,
	L2_MTU = 512,              /* this end's receive MTU on the LE channel (BT_RCVMTU) */
	BT_LE_PUBLIC = 1,          /* BDADDR_LE_PUBLIC */
	BT_LE_RANDOM = 2
};

typedef struct {
	unsigned short family;
	u16 psm;                   /* little-endian */
	u8 bdaddr[6];              /* little-endian: the text's last byte first */
	u16 cid;
	u8 type;
} l2_addr;

enum {
	RX_BYTES = 1 << 15,
	CONNECT_US = 20000000      /* a connection that has not come by then fails */
};

typedef enum { C_IDLE = 0, C_LE_CONNECT, C_LE_RESOLVE, C_L2CAP, C_CLASSIC } c_step;

static struct {
	bust_dbus bus;
	bool open;
	char adapter[160];         /* the first org.bluez.Adapter1's path */
	/* classic */
	bool profile;              /* registered (kept: an unregistered profile closes its connections) */
	int rfcomm_fd;             /* a connection's socket bluetoothd handed over, not yet taken */
	char rfcomm_dev[160];
	bool discoverable_set, discoverable_was;
	/* LE, hosting */
	bool hosting;
	char name[BUST_BT_NAME];
	int l2_listen;             /* the channel's listening socket (-1 none) */
	u16 psm;
	bool app;                  /* the GATT application registered (kept while a GATT stream may use it) */
	bool adv;                  /* the advertisement registered */
	/* the GATT stream, the host's side */
	bool sub;                  /* a client subscribed to TX */
	bool sub_taken;            /* its link made */
	bool sub_gone;             /* it stopped (StopNotify): the link's read ends */
	u8 rx[RX_BYTES];
	int rx_len;
	int mtu;                   /* the ATT MTU the client exchanged (WriteValue's option), 23 until told */
	/* joining */
	bool scanning;
	bust_bt_device near[BUST_BT_DEVICES];
	int near_count;
	c_step step;
	char dev[160];             /* the device's path */
	char dev_name[BUST_BT_NAME];
	bool dev_le, dev_classic;
	char dev_address[24];
	int l2_fd;                 /* the LE channel connecting (-1 none) */
	char rx_path[160], tx_path[160];   /* the device's RX and TX characteristics (the GATT stream's) */
	u32 serial;                /* the call under way (Connect, ConnectProfile) */
	bool call_done, call_failed;
	char call_error[96];
	u64 step_us, start_us;
} L = { .rfcomm_fd = -1, .l2_listen = -1, .mtu = 23, .l2_fd = -1 };

static u64 now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (u64)ts.tv_sec * 1000000u + (u64)ts.tv_nsec / 1000u;
}

static void bus_lost(void)
{
	bust_dbus_close(&L.bus);
	L.open = L.profile = L.app = L.adv = false;
	L.adapter[0] = 0;
}

static bool bus(char *const why, int const cap)
{
	if (!L.open) {
		L.open = bust_dbus_open_system(&L.bus, why, cap);
	}
	return L.open;
}

static void close_fds(bust_dbus_msg *const m)
{
	for (int i = 0; i < m->nfds; i++) {
		close(m->fds[i]);
	}
	m->nfds = 0;
}

/* ---- the objects BlueZ calls ---- */

static char const *const SVC_UUIDS[1] = { BUST_BT_UUID };

static void props_service(bust_dbus_w *const w)
{
	bust_dbus_w_array(w, 8);
	bust_dbus_w_entry_str(w, "UUID", BUST_BT_UUID);
	bust_dbus_w_entry_bool(w, "Primary", true);
	bust_dbus_w_array_end(w);
}

static void props_char(bust_dbus_w *const w, char const *const uuid, char const *const *const flags, int const n)
{
	bust_dbus_w_array(w, 8);
	bust_dbus_w_entry_str(w, "UUID", uuid);
	bust_dbus_w_entry_path(w, "Service", SVC_PATH);
	bust_dbus_w_entry_strs(w, "Flags", flags, n);
	bust_dbus_w_array_end(w);
}

/* One object of GetManagedObjects' answer: its path, then its one interface with its properties. */
static void object_begin(bust_dbus_w *const w, char const *const path, char const *const iface)
{
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, path);
	bust_dbus_w_array(w, 8);
	bust_dbus_w_struct(w);
	bust_dbus_w_str(w, iface);
}

static void object_end(bust_dbus_w *const w) { bust_dbus_w_array_end(w); }

static void answer_objects(bust_dbus_msg const *const m)
{
	static char const *const f_read[1] = { "read" };
	static char const *const f_write[2] = { "write-without-response", "write" };
	static char const *const f_notify[1] = { "notify" };
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_array(&w, 8);
	object_begin(&w, SVC_PATH, "org.bluez.GattService1");
	props_service(&w);
	object_end(&w);
	object_begin(&w, PSM_PATH, "org.bluez.GattCharacteristic1");
	props_char(&w, BUST_BT_PSM_UUID, f_read, 1);
	object_end(&w);
	object_begin(&w, RX_PATH, "org.bluez.GattCharacteristic1");
	props_char(&w, BUST_BT_RX_UUID, f_write, 2);
	object_end(&w);
	object_begin(&w, TX_PATH, "org.bluez.GattCharacteristic1");
	props_char(&w, BUST_BT_TX_UUID, f_notify, 1);
	object_end(&w);
	bust_dbus_w_array_end(&w);
	bust_dbus_return(&L.bus, m, "a{oa{sa{sv}}}", &w);
}

static void answer_adv_props(bust_dbus_msg const *const m)
{
	char name[12];   /* the advertisement's room after the flags and the 128-bit UUID: 8 bytes of name */
	snprintf(name, sizeof(name), "%.8s", L.name[0] ? L.name : "PLAYER");
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_array(&w, 8);
	bust_dbus_w_entry_str(&w, "Type", "peripheral");
	bust_dbus_w_entry_strs(&w, "ServiceUUIDs", SVC_UUIDS, 1);
	bust_dbus_w_entry_str(&w, "LocalName", name);
	bust_dbus_w_entry_bool(&w, "Discoverable", true);
	bust_dbus_w_array_end(&w);
	bust_dbus_return(&L.bus, m, "a{sv}", &w);
}

/* The options' "mtu" (q) and "offset" (q) of a ReadValue or WriteValue. */
static void read_options(bust_dbus_r *const r, int *const mtu, int *const offset)
{
	int const end = bust_dbus_r_array(r, 8);
	while (r->n < end && !r->bad) {
		bust_dbus_r_struct(r);
		char key[32], vs[8];
		bust_dbus_r_str(r, key, sizeof(key));
		bust_dbus_r_sig(r, vs, sizeof(vs));
		char const *sig = vs;
		if (!strcmp(key, "mtu") && !strcmp(vs, "q")) {
			*mtu = bust_dbus_r_u16(r);
		} else if (!strcmp(key, "offset") && !strcmp(vs, "q")) {
			*offset = bust_dbus_r_u16(r);
		} else {
			bust_dbus_r_skip(r, &sig);
		}
	}
}

static void on_char_call(bust_dbus_msg const *const m)
{
	if (!strcmp(m->path, PSM_PATH) && !strcmp(m->member, "ReadValue")) {
		bust_dbus_r r;
		bust_dbus_r_init(&r, m);
		int mtu = 0, offset = 0;
		read_options(&r, &mtu, &offset);
		u8 v[2];
		wr16(v, L.hosting ? L.psm : 0);
		static bust_dbus_w w;
		bust_dbus_w_init(&w);
		bust_dbus_w_bytes(&w, v + (offset < 2 ? offset : 2), offset < 2 ? 2 - offset : 0);
		bust_dbus_return(&L.bus, m, "ay", &w);
		return;
	}
	if (!strcmp(m->path, RX_PATH) && !strcmp(m->member, "WriteValue")) {
		bust_dbus_r r;
		bust_dbus_r_init(&r, m);
		u8 v[600];
		int const n = bust_dbus_r_bytes(&r, v, sizeof(v));
		int mtu = 0, offset = 0;
		read_options(&r, &mtu, &offset);
		if (mtu >= 23) {
			L.mtu = mtu;
		}
		if (L.sub && n > 0 && L.rx_len + n <= RX_BYTES) {
			memcpy(L.rx + L.rx_len, v, (size_t)n);
			L.rx_len += n;
		}
		bust_dbus_return(&L.bus, m, "", NULL);
		return;
	}
	if (!strcmp(m->path, TX_PATH) && !strcmp(m->member, "StartNotify")) {
		if (L.hosting && !L.sub) {
			L.sub = true;
			L.sub_taken = L.sub_gone = false;
			L.rx_len = 0;
			bust_log("net: a Bluetooth LE guest subscribed (the GATT stream)");
		}
		bust_dbus_return(&L.bus, m, "", NULL);
		return;
	}
	if (!strcmp(m->path, TX_PATH) && !strcmp(m->member, "StopNotify")) {
		L.sub_gone = true;
		bust_dbus_return(&L.bus, m, "", NULL);
		return;
	}
	bust_dbus_error(&L.bus, m, "org.bluez.Error.NotSupported", "not supported");
}

static void on_new_connection(bust_dbus_msg *const m)
{
	bust_dbus_r r;
	bust_dbus_r_init(&r, m);
	char dev[160];
	bust_dbus_r_str(&r, dev, sizeof(dev));
	u32 const idx = bust_dbus_r_u32(&r);
	int const fd = !r.bad && (int)idx < m->nfds ? m->fds[idx] : -1;
	for (int i = 0; i < m->nfds; i++) {
		if (m->fds[i] != fd) {
			close(m->fds[i]);
		}
	}
	m->nfds = 0;
	if (fd < 0) {
		bust_dbus_error(&L.bus, m, "org.bluez.Error.Rejected", "no descriptor");
		return;
	}
	bool const wanted = (L.hosting && L.rfcomm_fd < 0) || (L.step == C_CLASSIC && !strcmp(dev, L.dev));
	if (!wanted) {
		close(fd);
		bust_dbus_error(&L.bus, m, "org.bluez.Error.Rejected", "busy");
		return;
	}
	if (L.rfcomm_fd >= 0) {
		close(L.rfcomm_fd);
	}
	L.rfcomm_fd = fd;
	snprintf(L.rfcomm_dev, sizeof(L.rfcomm_dev), "%s", dev);
	bust_dbus_return(&L.bus, m, "", NULL);
	bust_log("net: Bluetooth classic connection from %s", dev);
}

/* What the bus sends between our calls: BlueZ's calls on our objects, the answers to a call under way. */
static void on_msg(void *const user, bust_dbus_msg *const m)
{
	(void)user;
	if (m->type == BUST_DBUS_CALL) {
		if (!strcmp(m->path, PROFILE_PATH) && !strcmp(m->iface, "org.bluez.Profile1")) {
			if (!strcmp(m->member, "NewConnection")) {
				on_new_connection(m);
				return;
			}
			bust_dbus_return(&L.bus, m, "", NULL);   /* Release, RequestDisconnection */
		} else if (!strcmp(m->path, APP_PATH) && !strcmp(m->member, "GetManagedObjects")) {
			answer_objects(m);
		} else if (!strcmp(m->path, ADV_PATH) && !strcmp(m->member, "GetAll")) {
			answer_adv_props(m);
		} else if (!strcmp(m->path, ADV_PATH) && !strcmp(m->member, "Release")) {
			L.adv = false;
			bust_dbus_return(&L.bus, m, "", NULL);
		} else if (!strncmp(m->path, SVC_PATH "/", sizeof(SVC_PATH)) && !strcmp(m->iface, "org.bluez.GattCharacteristic1")) {
			on_char_call(m);
		} else {
			bust_dbus_error(&L.bus, m, "org.freedesktop.DBus.Error.UnknownMethod", "unknown");
		}
		close_fds(m);
		return;
	}
	if ((m->type == BUST_DBUS_RETURN || m->type == BUST_DBUS_ERROR) && L.serial && m->reply_serial == L.serial) {
		L.call_done = true;
		L.call_failed = m->type == BUST_DBUS_ERROR;
		if (L.call_failed) {
			bust_dbus_r r;
			bust_dbus_r_init(&r, m);
			char text[80] = "";
			if (m->sig[0] == 's') {
				bust_dbus_r_str(&r, text, sizeof(text));
			}
			snprintf(L.call_error, sizeof(L.call_error), "%s", text[0] ? text : m->error);
		}
	}
	close_fds(m);
}

static void pump(void)
{
	if (!L.open) {
		return;
	}
	bust_dbus_msg m;
	int k;
	while ((k = bust_dbus_read(&L.bus, &m, 0)) == 1) {
		on_msg(NULL, &m);
	}
	if (k < 0) {
		bus_lost();
	}
}

/* A call answered within `ms` (our objects answered meanwhile): 1 returned, 0 an error (its name in m->error), -1 none. */
static int call_wait(char const *const dest, char const *const path, char const *const iface, char const *const member,
	char const *const sig, bust_dbus_w const *const body, bust_dbus_msg *const m, int const ms)
{
	u32 const s = bust_dbus_call(&L.bus, dest, path, iface, member, sig, body);
	int const k = s ? bust_dbus_wait(&L.bus, s, m, ms, on_msg, NULL) : -1;
	if (k < 0 && !s) {
		return -1;
	}
	if (k < 0) {
		bus_lost();
	}
	return k;
}

/* ---- the object list ---- */

typedef struct {
	char path[160];
	char name[BUST_BT_NAME], alias[BUST_BT_NAME];
	char player[BUST_BT_NAME];   /* the service data under the game's UUID: the host's player (an Android host's scan response) */
	char address[24], address_type[12];
	bool offers, le, classic, resolved, connected, has_rssi;
	s16 rssi;
} dev_info;

typedef struct {
	char path[160];
	char uuid[48];
} char_info;

/* GetManagedObjects read: the first adapter (its path and power), the devices (or the one at `only`), the characteristics
 * under `chars_of`. False when BlueZ has no adapter or did not answer. */
static bool objects(bool *const powered, bool *const discoverable, dev_info *const devs, int *const ndev, int const max_dev, char const *const only,
	char const *const chars_of, char_info *const chars, int *const nchar, int const max_char)
{
	*powered = false;
	if (discoverable) {
		*discoverable = false;
	}
	if (ndev) {
		*ndev = 0;
	}
	if (nchar) {
		*nchar = 0;
	}
	bust_dbus_msg m;
	int const k = call_wait("org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", "", NULL, &m, 2000);
	if (k != 1 || strcmp(m.sig, "a{oa{sa{sv}}}") != 0) {
		return false;
	}
	bool adapter = false;
	size_t const chars_len = chars_of ? strlen(chars_of) : 0;
	bust_dbus_r r;
	bust_dbus_r_init(&r, &m);
	int const end = bust_dbus_r_array(&r, 8);
	while (r.n < end && !r.bad) {
		bust_dbus_r_struct(&r);
		char path[160];
		bust_dbus_r_str(&r, path, sizeof(path));
		int const ifaces = bust_dbus_r_array(&r, 8);
		dev_info d;
		memset(&d, 0, sizeof(d));
		snprintf(d.path, sizeof(d.path), "%s", path);
		bool device = false, characteristic = false;
		char cuuid[48] = "";
		while (r.n < ifaces && !r.bad) {
			bust_dbus_r_struct(&r);
			char iface[64];
			bust_dbus_r_str(&r, iface, sizeof(iface));
			bool const is_dev = !strcmp(iface, "org.bluez.Device1"), is_adapter = !strcmp(iface, "org.bluez.Adapter1") && !adapter;
			bool const is_char = !strcmp(iface, "org.bluez.GattCharacteristic1");
			device = device || is_dev;
			characteristic = characteristic || is_char;
			if (is_adapter) {
				adapter = true;
				snprintf(L.adapter, sizeof(L.adapter), "%s", path);
			}
			int const props = bust_dbus_r_array(&r, 8);
			while (r.n < props && !r.bad) {
				bust_dbus_r_struct(&r);
				char key[48], vs[16];
				bust_dbus_r_str(&r, key, sizeof(key));
				bust_dbus_r_sig(&r, vs, sizeof(vs));
				char const *sig = vs;
				if (is_adapter && !strcmp(key, "Powered") && !strcmp(vs, "b")) {
					*powered = bust_dbus_r_bool(&r);
				} else if (is_adapter && discoverable && !strcmp(key, "Discoverable") && !strcmp(vs, "b")) {
					*discoverable = bust_dbus_r_bool(&r);
				} else if (is_dev && !strcmp(key, "Name") && !strcmp(vs, "s")) {
					bust_dbus_r_str(&r, d.name, sizeof(d.name));
				} else if (is_dev && !strcmp(key, "Alias") && !strcmp(vs, "s")) {
					bust_dbus_r_str(&r, d.alias, sizeof(d.alias));
				} else if (is_dev && !strcmp(key, "Address") && !strcmp(vs, "s")) {
					bust_dbus_r_str(&r, d.address, sizeof(d.address));
				} else if (is_dev && !strcmp(key, "AddressType") && !strcmp(vs, "s")) {
					bust_dbus_r_str(&r, d.address_type, sizeof(d.address_type));
					d.le = d.le || !strcmp(d.address_type, "random");
				} else if (is_dev && !strcmp(key, "RSSI") && !strcmp(vs, "n")) {
					d.rssi = (s16)bust_dbus_r_u16(&r);
					d.has_rssi = true;
				} else if (is_dev && !strcmp(key, "AdvertisingFlags") && !strcmp(vs, "ay")) {
					d.le = true;   /* an LE advertisement's flags */
					bust_dbus_r_skip(&r, &sig);
				} else if (is_dev && !strcmp(key, "Class") && !strcmp(vs, "u")) {
					d.classic = true;   /* a classic inquiry's class of device */
					bust_dbus_r_u32(&r);
				} else if (is_dev && !strcmp(key, "ServicesResolved") && !strcmp(vs, "b")) {
					d.resolved = bust_dbus_r_bool(&r);
				} else if (is_dev && !strcmp(key, "Connected") && !strcmp(vs, "b")) {
					d.connected = bust_dbus_r_bool(&r);
				} else if (is_dev && !strcmp(key, "ServiceData") && !strcmp(vs, "a{sv}")) {
					int const send = bust_dbus_r_array(&r, 8);
					while (r.n < send && !r.bad) {
						bust_dbus_r_struct(&r);
						char u[48], uvs[8];
						bust_dbus_r_str(&r, u, sizeof(u));
						bust_dbus_r_sig(&r, uvs, sizeof(uvs));
						char const *usig = uvs;
						if (!strcasecmp(u, BUST_BT_UUID) && !strcmp(uvs, "ay")) {
							int const k = bust_dbus_r_bytes(&r, (u8 *)d.player, (int)sizeof(d.player) - 1);
							d.player[k > 0 ? k : 0] = 0;
						} else {
							bust_dbus_r_skip(&r, &usig);
						}
					}
				} else if (is_dev && !strcmp(key, "UUIDs") && !strcmp(vs, "as")) {
					int const uend = bust_dbus_r_array(&r, 4);
					while (r.n < uend && !r.bad) {
						char u[48];
						bust_dbus_r_str(&r, u, sizeof(u));
						d.offers = d.offers || !strcasecmp(u, BUST_BT_UUID);
					}
				} else if (is_char && !strcmp(key, "UUID") && !strcmp(vs, "s")) {
					bust_dbus_r_str(&r, cuuid, sizeof(cuuid));
				} else {
					bust_dbus_r_skip(&r, &sig);
				}
			}
		}
		if (device && devs && *ndev < max_dev && (!only || !strcmp(path, only))) {
			devs[(*ndev)++] = d;
		}
		if (characteristic && chars && chars_of && *nchar < max_char && !strncmp(path, chars_of, chars_len) && path[chars_len] == '/') {
			snprintf(chars[*nchar].path, sizeof(chars[*nchar].path), "%s", path);
			snprintf(chars[*nchar].uuid, sizeof(chars[*nchar].uuid), "%s", cuuid);
			(*nchar)++;
		}
	}
	if (r.bad) {
		bust_log("net: BlueZ's object list did not read");
	}
	return adapter;
}

bool bust_bt_permitted(void) { return true; }   /* nothing asked here before a host or a search */

bust_bt_state bust_bt_state_now(void)
{
	char why[96];
	if (!bus(why, sizeof(why))) {
		return BUST_BT_ABSENT;
	}
	pump();
	bool powered = false;
	if (!objects(&powered, NULL, NULL, NULL, 0, NULL, NULL, NULL, NULL, 0)) {
		return BUST_BT_ABSENT;
	}
	return powered ? BUST_BT_READY : BUST_BT_OFF;
}

char const *bust_bt_backend(void) { return "BlueZ (LE L2CAP, GATT, RFCOMM)"; }

/* ---- adapter properties ---- */

static bool set_adapter_bool(char const *const key, bool const value)
{
	if (!L.adapter[0]) {
		return false;
	}
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_str(&w, "org.bluez.Adapter1");
	bust_dbus_w_str(&w, key);
	bust_dbus_w_variant(&w, "b");
	bust_dbus_w_bool(&w, value);
	bust_dbus_msg m;
	return call_wait("org.bluez", L.adapter, "org.freedesktop.DBus.Properties", "Set", "ssv", &w, &m, 2000) == 1;
}

/* ---- scanning ---- */

bool bust_bt_scan_start(char *const why, int const cap)
{
	if (!bus(why, cap)) {
		return false;
	}
	pump();
	bool powered = false;
	if (!objects(&powered, NULL, NULL, NULL, 0, NULL, NULL, NULL, NULL, 0) || !powered) {
		snprintf(why, (size_t)cap, "Bluetooth is off");
		return false;
	}
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_array(&w, 8);
	bust_dbus_w_entry_strs(&w, "UUIDs", SVC_UUIDS, 1);
	bust_dbus_w_entry_str(&w, "Transport", "auto");
	bust_dbus_w_entry_bool(&w, "DuplicateData", true);
	bust_dbus_w_array_end(&w);
	bust_dbus_msg m;
	if (call_wait("org.bluez", L.adapter, "org.bluez.Adapter1", "SetDiscoveryFilter", "a{sv}", &w, &m, 2000) != 1) {
		bust_log("net: BlueZ took no discovery filter (%s): every device listed by its services", m.error);
	}
	int const k = call_wait("org.bluez", L.adapter, "org.bluez.Adapter1", "StartDiscovery", "", NULL, &m, 3000);
	if (k != 1 && !(k == 0 && strstr(m.error, "InProgress"))) {
		snprintf(why, (size_t)cap, "BlueZ did not start a search%s%s", k == 0 ? ": " : "", k == 0 ? m.error : "");
		return false;
	}
	L.scanning = true;
	L.near_count = 0;
	bust_log("net: looking for nearby devices offering the game");
	return true;
}

int bust_bt_nearby(bust_bt_device *const out, int const max)
{
	if (!L.scanning || !L.open) {
		return 0;
	}
	pump();
	static dev_info devs[64];
	int n = 0;
	bool powered;
	if (!objects(&powered, NULL, devs, &n, 64, NULL, NULL, NULL, NULL, 0)) {
		return 0;
	}
	u64 const now = now_us();
	for (int i = 0; i < n; i++) {
		dev_info const *const d = &devs[i];
		if (!d->offers || !d->has_rssi) {
			continue;   /* not the game's, or not heard in this search */
		}
		bust_bt_device e;
		memset(&e, 0, sizeof(e));
		snprintf(e.name, sizeof(e.name), "%s", d->player[0] ? d->player : d->name[0] ? d->name : d->alias[0] ? d->alias : d->address);
		snprintf(e.id, sizeof(e.id), "%.159s", d->path);
		e.le = d->le || !d->classic;
		e.classic = d->classic;
		e.rssi = d->rssi;
		e.seen_us = now;
		L.near_count = bust_bt_list_heard(L.near, L.near_count, BUST_BT_DEVICES, &e);
	}
	L.near_count = bust_bt_list_fresh(L.near, L.near_count, now);
	int const k = L.near_count < max ? L.near_count : max;
	memcpy(out, L.near, sizeof(out[0]) * (size_t)k);
	return k;
}

void bust_bt_scan_stop(void)
{
	if (!L.scanning) {
		return;
	}
	L.scanning = false;
	if (L.open && L.adapter[0]) {
		bust_dbus_msg m;
		call_wait("org.bluez", L.adapter, "org.bluez.Adapter1", "StopDiscovery", "", NULL, &m, 2000);
	}
}

/* ---- hosting ---- */

static bool register_profile(char *const why, int const cap)
{
	if (L.profile) {
		return true;
	}
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_str(&w, PROFILE_PATH);
	bust_dbus_w_str(&w, BUST_BT_UUID);
	bust_dbus_w_array(&w, 8);
	bust_dbus_w_entry_str(&w, "Name", "OpenGroove");
	bust_dbus_w_entry_bool(&w, "RequireAuthentication", false);
	bust_dbus_w_entry_bool(&w, "RequireAuthorization", false);
	bust_dbus_w_entry_bool(&w, "AutoConnect", false);
	bust_dbus_w_array_end(&w);
	bust_dbus_msg m;
	int const k = call_wait("org.bluez", "/org/bluez", "org.bluez.ProfileManager1", "RegisterProfile", "osa{sv}", &w, &m, 3000);
	if (k == 1 || (k == 0 && !strcmp(m.error, "org.bluez.Error.AlreadyExists"))) {
		L.profile = true;
		return true;
	}
	snprintf(why, (size_t)cap, "BlueZ refused the game's classic service%s%.48s", k == 0 && m.error[0] ? ": " : "", k == 0 ? m.error : "");
	return false;
}

/* The LE channel's listening socket on a PSM the kernel picks. */
static bool l2_listen(void)
{
	if (L.l2_listen >= 0) {
		return true;
	}
	int const fd = socket(BT_AF, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, BT_L2CAP);
	if (fd < 0) {
		bust_log("net: no L2CAP socket (%s)", strerror(errno));
		return false;
	}
	l2_addr a;
	memset(&a, 0, sizeof(a));
	a.family = BT_AF;
	a.type = BT_LE_PUBLIC;   /* the LE transport; psm 0: the kernel's next free one of the LE range */
	socklen_t len = sizeof(a);
	u16 const rmtu = L2_MTU;
	setsockopt(fd, BT_SOL, BT_OPT_RCVMTU, &rmtu, sizeof(rmtu));
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(fd, 1) != 0 || getsockname(fd, (struct sockaddr *)&a, &len) != 0) {
		bust_log("net: the LE channel could not listen (%s)", strerror(errno));
		close(fd);
		return false;
	}
	u8 p[2];
	memcpy(p, &a.psm, 2);
	L.psm = rd16(p);
	L.l2_listen = fd;
	bust_log("net: the LE channel listens on PSM 0x%04x", (unsigned)L.psm);
	return true;
}

static bool register_app(void)
{
	if (L.app) {
		return true;
	}
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_str(&w, APP_PATH);
	bust_dbus_w_array(&w, 8);
	bust_dbus_w_array_end(&w);
	bust_dbus_msg m;
	int const k = call_wait("org.bluez", L.adapter, "org.bluez.GattManager1", "RegisterApplication", "oa{sv}", &w, &m, 5000);
	L.app = k == 1 || (k == 0 && !strcmp(m.error, "org.bluez.Error.AlreadyExists"));
	if (!L.app) {
		bust_log("net: BlueZ refused the game's GATT service (%s)", k == 0 ? m.error : "no answer");
	}
	return L.app;
}

static bool register_adv(void)
{
	if (L.adv) {
		return true;
	}
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_str(&w, ADV_PATH);
	bust_dbus_w_array(&w, 8);
	bust_dbus_w_array_end(&w);
	bust_dbus_msg m;
	int const k = call_wait("org.bluez", L.adapter, "org.bluez.LEAdvertisingManager1", "RegisterAdvertisement", "oa{sv}", &w, &m, 5000);
	L.adv = k == 1 || (k == 0 && !strcmp(m.error, "org.bluez.Error.AlreadyExists"));
	if (!L.adv) {
		bust_log("net: BlueZ did not advertise the game (%s)", k == 0 ? m.error : "no answer");
	}
	return L.adv;
}

static void unregister_adv(void)
{
	if (!L.adv || !L.open) {
		L.adv = false;
		return;
	}
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_str(&w, ADV_PATH);
	bust_dbus_msg m;
	call_wait("org.bluez", L.adapter, "org.bluez.LEAdvertisingManager1", "UnregisterAdvertisement", "o", &w, &m, 2000);
	L.adv = false;
}

bool bust_bt_host_start(char const *const name, char *const why, int const cap)
{
	if (!bus(why, cap)) {
		return false;
	}
	pump();
	bool powered = false, discoverable = false;
	if (!objects(&powered, &discoverable, NULL, NULL, 0, NULL, NULL, NULL, NULL, 0) || !powered) {
		snprintf(why, (size_t)cap, "Bluetooth is off");
		return false;
	}
	snprintf(L.name, sizeof(L.name), "%s", name && name[0] ? name : "PLAYER");
	L.hosting = true;
	L.sub = L.sub_taken = L.sub_gone = false;
	L.mtu = 23;
	/* LE: the channel (without it the GATT stream alone), the GATT service with its PSM, the advertisement */
	if (!l2_listen()) {
		L.psm = 0;
	}
	bool const gatt = register_app();
	bool const advertised = gatt && register_adv();
	/* classic: the profile, the adapter discoverable while hosting */
	char cwhy[96] = "";
	bool const classic = register_profile(cwhy, sizeof(cwhy));
	if (classic && !discoverable && set_adapter_bool("Discoverable", true)) {
		L.discoverable_set = true;
		L.discoverable_was = false;
	}
	if (!advertised && !classic) {
		L.hosting = false;
		snprintf(why, (size_t)cap, "%s", cwhy[0] ? cwhy : "BlueZ offers neither LE advertising nor a classic service");
		return false;
	}
	bust_log("net: offering the game over Bluetooth%s%s as %s", advertised ? " LE" : "", classic ? " and classic" : "", L.name);
	return true;
}

/* The GATT stream, the host's side: RX's writes in, TX's notifications out (PropertiesChanged on Value). */
static int sub_write(void *const user, u8 const *const bytes, int const len)
{
	(void)user;
	if (!L.open || L.sub_gone) {
		return -1;
	}
	int const chunk = (L.mtu > 515 ? 515 : L.mtu) - 3;
	int done = 0;
	while (done < len) {
		int const n = len - done < chunk ? len - done : chunk;
		static bust_dbus_w w;
		bust_dbus_w_init(&w);
		bust_dbus_w_str(&w, "org.bluez.GattCharacteristic1");
		bust_dbus_w_array(&w, 8);
		bust_dbus_w_entry_bytes(&w, "Value", bytes + done, n);
		bust_dbus_w_array_end(&w);
		bust_dbus_w_array(&w, 4);
		bust_dbus_w_array_end(&w);
		if (!bust_dbus_signal(&L.bus, TX_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged", "sa{sv}as", &w)) {
			return done ? done : -1;
		}
		done += n;
	}
	return done;
}

static int sub_read(void *const user, u8 *const bytes, int const cap)
{
	(void)user;
	pump();
	if (L.rx_len == 0) {
		return L.sub_gone || !L.open ? -1 : 0;
	}
	int const n = L.rx_len < cap ? L.rx_len : cap;
	memcpy(bytes, L.rx, (size_t)n);
	memmove(L.rx, L.rx + n, (size_t)(L.rx_len - n));
	L.rx_len -= n;
	return n;
}

static void sub_close(void *const user)
{
	(void)user;
	L.sub = L.sub_taken = false;
	L.rx_len = 0;
}

/* A packet socket's MTU (BT_SNDMTU / BT_RCVMTU), `fallback` when the kernel does not say. */
static int sock_mtu(int const fd, int const opt, int const fallback)
{
	u16 mtu = 0;
	socklen_t len = sizeof(mtu);
	if (getsockopt(fd, BT_SOL, opt, &mtu, &len) != 0 || mtu < 23) {
		return fallback;
	}
	return mtu;
}

static bust_link *take_rfcomm(char const *const what)
{
	int const fd = L.rfcomm_fd;
	L.rfcomm_fd = -1;
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
	return bust_stream_link_socket(fd, false, what);
}

bust_link *bust_bt_host_accept(void)
{
	pump();
	if (!L.hosting) {
		return NULL;
	}
	if (L.rfcomm_fd >= 0) {
		char what[64] = "Bluetooth";
		char const *const slash = strrchr(L.rfcomm_dev, '/');
		if (slash && !strncmp(slash, "/dev_", 5)) {
			snprintf(what, sizeof(what), "Bluetooth %s", slash + 5);
		}
		L.hosting = false;
		return take_rfcomm(what);
	}
	if (L.l2_listen >= 0) {
		l2_addr a;
		socklen_t len = sizeof(a);
		int const fd = accept(L.l2_listen, (struct sockaddr *)&a, &len);
		if (fd >= 0) {
			fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
			fcntl(fd, F_SETFD, FD_CLOEXEC);
			char what[64];
			snprintf(what, sizeof(what), "Bluetooth LE %02X:%02X:%02X:%02X:%02X:%02X", a.bdaddr[5], a.bdaddr[4], a.bdaddr[3], a.bdaddr[2],
				a.bdaddr[1], a.bdaddr[0]);
			int const mtu = sock_mtu(fd, BT_OPT_SNDMTU, 23);
			bust_log("net: %s on the LE channel (MTU %d)", what, mtu);
			L.hosting = false;
			return bust_stream_link_packets(fd, false, what, mtu, sock_mtu(fd, BT_OPT_RCVMTU, L2_MTU));
		}
	}
	if (L.sub && !L.sub_taken) {
		L.sub_taken = true;
		L.hosting = false;
		bust_stream_pipe const p = { NULL, sub_write, sub_read, sub_close };
		return bust_stream_link_pipe(&p, "Bluetooth LE (GATT)");
	}
	return NULL;
}

void bust_bt_host_stop(void)
{
	L.hosting = false;
	unregister_adv();
	if (L.l2_listen >= 0) {
		close(L.l2_listen);
		L.l2_listen = -1;
	}
	if (L.discoverable_set) {
		set_adapter_bool("Discoverable", L.discoverable_was);
		L.discoverable_set = false;
	}
	if (L.rfcomm_fd >= 0) {
		close(L.rfcomm_fd);
		L.rfcomm_fd = -1;
	}
	/* the profile and the GATT application stay: a link taken from them lives on them */
}

/* ---- joining ---- */

/* The GATT stream, the guest's side: TX's notifications on one socket (AcquireNotify), RX's writes on another
 * (AcquireWrite), each a packet. */
typedef struct {
	int nfd, wfd;
	int wmax;                  /* a write's bytes: the ATT MTU less 3 */
	u8 pend[600];              /* a notification read but not yet taken */
	int pend_len, pend_at;
} gatt_fds;

static int fds_write(void *const user, u8 const *const bytes, int const len)
{
	gatt_fds *const g = user;
	int done = 0;
	while (done < len) {
		int const n = len - done < g->wmax ? len - done : g->wmax;
		ssize_t const k = send(g->wfd, bytes + done, (size_t)n, MSG_NOSIGNAL);
		if (k < 0) {
			return errno == EAGAIN || errno == EWOULDBLOCK ? done : -1;
		}
		done += (int)k;
	}
	return done;
}

static int fds_read(void *const user, u8 *const bytes, int const cap)
{
	gatt_fds *const g = user;
	if (g->pend_at >= g->pend_len) {
		ssize_t const k = recv(g->nfd, g->pend, sizeof(g->pend), 0);
		if (k == 0) {
			return -1;
		}
		if (k < 0) {
			return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
		}
		g->pend_len = (int)k;
		g->pend_at = 0;
	}
	int const n = g->pend_len - g->pend_at < cap ? g->pend_len - g->pend_at : cap;
	memcpy(bytes, g->pend + g->pend_at, (size_t)n);
	g->pend_at += n;
	return n;
}

static void fds_close(void *const user)
{
	gatt_fds *const g = user;
	close(g->nfd);
	close(g->wfd);
	free(g);
}

/* AcquireNotify / AcquireWrite on a remote characteristic: its socket and the MTU, -1 none. */
static int acquire(char const *const path, char const *const member, int *const mtu)
{
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_array(&w, 8);
	bust_dbus_w_array_end(&w);
	bust_dbus_msg m;
	if (call_wait("org.bluez", path, "org.bluez.GattCharacteristic1", member, "a{sv}", &w, &m, 4000) != 1 || strcmp(m.sig, "hq") != 0) {
		bust_log("net: %s on %s failed (%s)", member, path, m.error);
		return -1;
	}
	bust_dbus_r r;
	bust_dbus_r_init(&r, &m);
	u32 const idx = bust_dbus_r_u32(&r);
	*mtu = bust_dbus_r_u16(&r);
	int fd = -1;
	for (int i = 0; i < m.nfds; i++) {
		if ((u32)i == idx && !r.bad) {
			fd = m.fds[i];
		} else {
			close(m.fds[i]);
		}
	}
	m.nfds = 0;
	if (fd >= 0) {
		fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
	}
	return fd;
}

/* The GATT stream to the device: AcquireNotify on TX, AcquireWrite on RX. */
static bust_link *le_gatt(char *const why, int const cap)
{
	int nmtu = 23, wmtu = 23;
	int const nfd = L.tx_path[0] ? acquire(L.tx_path, "AcquireNotify", &nmtu) : -1;
	int const wfd = nfd >= 0 && L.rx_path[0] ? acquire(L.rx_path, "AcquireWrite", &wmtu) : -1;
	if (nfd < 0 || wfd < 0) {
		if (nfd >= 0) {
			close(nfd);
		}
		snprintf(why, (size_t)cap, "the device's GATT stream did not open");
		return NULL;
	}
	gatt_fds *const g = calloc(1, sizeof(*g));
	if (!g) {
		close(nfd);
		close(wfd);
		snprintf(why, (size_t)cap, "no memory");
		return NULL;
	}
	g->nfd = nfd;
	g->wfd = wfd;
	g->wmax = wmtu > 23 ? (wmtu > 515 ? 512 : wmtu - 3) : 20;
	bust_log("net: the GATT stream to %s (MTU %d)", L.dev_address, wmtu);
	bust_stream_pipe const p = { g, fds_write, fds_read, fds_close };
	char what[96];
	snprintf(what, sizeof(what), "Bluetooth LE %s (GATT)", L.dev_name);
	return bust_stream_link_pipe(&p, what);
}

/* The device's services known: its characteristics found and PSM read; the channel's connect begun when it has one (step
 * C_L2CAP), else the GATT stream. NULL with *why when neither way is there. */
static bust_link *le_begin(dev_info const *const d, char *const why, int const cap)
{
	static char_info ch[32];
	int nch = 0;
	bool powered;
	objects(&powered, NULL, NULL, NULL, 0, NULL, d->path, ch, &nch, 32);
	char const *psm_path = NULL;
	L.rx_path[0] = L.tx_path[0] = 0;
	for (int i = 0; i < nch; i++) {
		if (!strcasecmp(ch[i].uuid, BUST_BT_PSM_UUID)) {
			psm_path = ch[i].path;
		} else if (!strcasecmp(ch[i].uuid, BUST_BT_RX_UUID)) {
			snprintf(L.rx_path, sizeof(L.rx_path), "%.159s", ch[i].path);
		} else if (!strcasecmp(ch[i].uuid, BUST_BT_TX_UUID)) {
			snprintf(L.tx_path, sizeof(L.tx_path), "%.159s", ch[i].path);
		}
	}
	if (!psm_path && !(L.rx_path[0] && L.tx_path[0])) {
		snprintf(why, (size_t)cap, "the device does not offer the game over LE");
		return NULL;
	}
	snprintf(L.dev_address, sizeof(L.dev_address), "%s", d->address);
	u16 psm = 0;
	if (psm_path) {
		static bust_dbus_w w;
		bust_dbus_w_init(&w);
		bust_dbus_w_array(&w, 8);
		bust_dbus_w_array_end(&w);
		bust_dbus_msg m;
		if (call_wait("org.bluez", psm_path, "org.bluez.GattCharacteristic1", "ReadValue", "a{sv}", &w, &m, 4000) == 1 && !strcmp(m.sig, "ay")) {
			bust_dbus_r r;
			bust_dbus_r_init(&r, &m);
			u8 v[2] = { 0, 0 };
			if (bust_dbus_r_bytes(&r, v, 2) == 2) {
				psm = rd16(v);
			}
		}
	}
	unsigned b[6];
	if (psm && sscanf(d->address, "%2x:%2x:%2x:%2x:%2x:%2x", &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]) == 6) {
		int const fd = socket(BT_AF, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, BT_L2CAP);
		l2_addr a;
		memset(&a, 0, sizeof(a));
		a.family = BT_AF;
		a.type = BT_LE_PUBLIC;
		u16 const rmtu = L2_MTU;
		if (fd >= 0) {
			setsockopt(fd, BT_SOL, BT_OPT_RCVMTU, &rmtu, sizeof(rmtu));
		}
		bool ok = fd >= 0 && bind(fd, (struct sockaddr *)&a, sizeof(a)) == 0;
		if (ok) {
			for (int i = 0; i < 6; i++) {
				a.bdaddr[i] = (u8)b[i];
			}
			u8 p[2];
			wr16(p, psm);
			memcpy(&a.psm, p, 2);
			a.type = !strcmp(d->address_type, "random") ? BT_LE_RANDOM : BT_LE_PUBLIC;
			ok = connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0 || errno == EINPROGRESS || errno == EAGAIN;
		}
		if (ok) {
			bust_log("net: opening the LE channel (PSM 0x%04x) to %s", (unsigned)psm, d->address);
			L.l2_fd = fd;
			L.step = C_L2CAP;
			L.step_us = now_us();
			return NULL;
		}
		bust_log("net: the LE channel could not open (%s): the GATT stream instead", strerror(errno));
		if (fd >= 0) {
			close(fd);
		}
	}
	return le_gatt(why, cap);
}

static void classic_start(void)
{
	char why[96];
	if (!register_profile(why, sizeof(why))) {
		L.call_done = L.call_failed = true;
		snprintf(L.call_error, sizeof(L.call_error), "%s", why);
		return;
	}
	static bust_dbus_w w;
	bust_dbus_w_init(&w);
	bust_dbus_w_str(&w, BUST_BT_UUID);
	L.step = C_CLASSIC;
	L.call_done = L.call_failed = false;
	L.serial = bust_dbus_call(&L.bus, "org.bluez", L.dev, "org.bluez.Device1", "ConnectProfile", "s", &w);
	L.step_us = now_us();
	bust_log("net: connecting to %s over classic Bluetooth", L.dev_name);
}

bust_link *bust_bt_connect(bust_bt_device const *const d, bool *const done, char *const why, int const cap)
{
	*done = false;
	if (L.step == C_IDLE || strcmp(L.dev, d->id) != 0) {
		bust_bt_connect_cancel();
		if (!bus(why, cap)) {
			*done = true;
			return NULL;
		}
		snprintf(L.dev, sizeof(L.dev), "%s", d->id);
		snprintf(L.dev_name, sizeof(L.dev_name), "%s", d->name);
		L.dev_le = d->le;
		L.dev_classic = d->classic;
		L.start_us = now_us();
		if (!d->le) {
			classic_start();
			return NULL;
		}
		L.step = C_LE_CONNECT;
		L.call_done = L.call_failed = false;
		L.serial = bust_dbus_call(&L.bus, "org.bluez", L.dev, "org.bluez.Device1", "Connect", "", NULL);
		L.step_us = now_us();
		bust_log("net: connecting to %s over Bluetooth LE", L.dev_name);
		return NULL;
	}
	pump();
	u64 const now = now_us();
	if (!L.open || now - L.start_us > CONNECT_US) {
		snprintf(why, (size_t)cap, "%s", L.open ? "the device did not answer" : "the system bus closed");
		*done = true;
		bust_bt_connect_cancel();
		return NULL;
	}
	if (L.step == C_LE_CONNECT && L.call_done) {
		if (L.call_failed) {
			bust_log("net: the LE connection failed (%s)", L.call_error);
			if (L.dev_classic) {
				classic_start();
				return NULL;
			}
			snprintf(why, (size_t)cap, "%s", L.call_error);
			*done = true;
			L.step = C_IDLE;
			return NULL;
		}
		L.step = C_LE_RESOLVE;
		L.serial = 0;
		L.step_us = now;
	}
	if (L.step == C_LE_RESOLVE && now - L.step_us >= 200000u) {
		L.step_us = now;
		static dev_info info[1];
		int n = 0;
		bool powered;
		objects(&powered, NULL, info, &n, 1, L.dev, NULL, NULL, NULL, 0);
		if (n == 1 && info[0].resolved) {
			char lwhy[96] = "";
			bust_link *const l = le_begin(&info[0], lwhy, sizeof(lwhy));
			if (l) {
				L.step = C_IDLE;
				*done = true;
				return l;
			}
			if (L.step == C_L2CAP) {
				return NULL;   /* the channel connecting */
			}
			if (L.dev_classic) {
				classic_start();
				return NULL;
			}
			snprintf(why, (size_t)cap, "%s", lwhy);
			*done = true;
			L.step = C_IDLE;
			return NULL;
		}
	}
	if (L.step == C_L2CAP) {
		int const c = bust_sock_connected(L.l2_fd);
		if (c != 0 || now - L.step_us > 8000000u) {
			int const fd = L.l2_fd;
			L.l2_fd = -1;
			L.step = C_IDLE;
			char lwhy[96] = "";
			bust_link *l = NULL;
			if (c > 0) {
				int const mtu = sock_mtu(fd, BT_OPT_SNDMTU, 23);
				bust_log("net: the LE channel is open (MTU %d)", mtu);
				char what[96];
				snprintf(what, sizeof(what), "Bluetooth LE %s", L.dev_name);
				l = bust_stream_link_packets(fd, false, what, mtu, sock_mtu(fd, BT_OPT_RCVMTU, L2_MTU));
			} else {
				close(fd);
				bust_log("net: the LE channel did not open: the GATT stream instead");
				l = le_gatt(lwhy, sizeof(lwhy));
			}
			if (!l) {
				snprintf(why, (size_t)cap, "%s", lwhy);
			}
			*done = true;
			return l;
		}
		return NULL;
	}
	if (L.step == C_CLASSIC) {
		if (L.rfcomm_fd >= 0 && !strcmp(L.rfcomm_dev, L.dev)) {
			L.step = C_IDLE;
			L.serial = 0;
			*done = true;
			char what[64];
			snprintf(what, sizeof(what), "Bluetooth %s", L.dev_name);
			return take_rfcomm(what);
		}
		if (L.call_done && L.call_failed) {
			snprintf(why, (size_t)cap, "%s", L.call_error);
			*done = true;
			L.step = C_IDLE;
			L.serial = 0;
			return NULL;
		}
	}
	return NULL;
}

void bust_bt_connect_cancel(void)
{
	if (L.l2_fd >= 0) {
		close(L.l2_fd);
		L.l2_fd = -1;
	}
	if (L.step == C_CLASSIC && L.open) {
		static bust_dbus_w w;
		bust_dbus_w_init(&w);
		bust_dbus_w_str(&w, BUST_BT_UUID);
		bust_dbus_call(&L.bus, "org.bluez", L.dev, "org.bluez.Device1", "DisconnectProfile", "s", &w);
	}
	L.step = C_IDLE;
	L.serial = 0;
}

#endif
