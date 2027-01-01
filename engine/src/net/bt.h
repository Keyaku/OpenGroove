/* bt.h — Bluetooth for netplay, through the system's own stack.
 *
 * No pairing: the host offers the game, the joining device looks for nearby devices offering it and connects to one. The
 * game's service UUID (BUST_BT_UUID) names it on every way a system gives an application:
 *
 *   LE (Bluetooth 4.0+): the host advertises the service UUID and its player's name, and serves a GATT service under the
 *       UUID with three characteristics: PSM (read: the L2CAP connection-oriented channel it listens on, u16
 *       little-endian, 0 none), RX (written by the guest, without response) and TX (notified to the guest). The guest
 *       reads PSM and opens that channel when both ends have them (Bluetooth 4.1+: iOS, macOS, Android 10+, Linux);
 *       otherwise the two characteristics carry the bytes (the GATT stream: Windows, whose applications have no such
 *       channel, and older Android).
 *   Classic (BR/EDR, every version from 2.0): an RFCOMM channel under the UUID's SDP record, for a system without LE. The
 *       host makes itself discoverable while it hosts; the guest's search (an inquiry) finds it by the UUID.
 *
 * Whichever way, the game gets a reliable byte stream and makes it a stream link (net/stream_link.h). One backend is built
 * per system (BUST_BT_*). .claude/docs/engine/NETPLAY.md "Bluetooth".
 */
#ifndef BUST_NET_BT_H
#define BUST_NET_BT_H

#include "link.h"

#if defined(__ANDROID__)
#define BUST_BT_ANDROID 1
#elif defined(__linux__)
#define BUST_BT_BLUEZ 1
#elif defined(_WIN32)
#define BUST_BT_WINSOCK 1
#elif defined(__APPLE__) && defined(BUST_APPLE_BT)
#define BUST_BT_APPLE 1
#else
#define BUST_BT_NONE 1
#endif

/* The game's service (LE's GATT service and advertisement, classic's SDP record). */
#define BUST_BT_UUID "7a2f3c1e-5b4d-4e8f-9a61-0c2d8b3e4f51"
/* LE: the L2CAP channel's PSM (read), the guest's bytes (write), the host's bytes (notify). */
#define BUST_BT_PSM_UUID "7a2f3c1f-5b4d-4e8f-9a61-0c2d8b3e4f51"
#define BUST_BT_RX_UUID "7a2f3c20-5b4d-4e8f-9a61-0c2d8b3e4f51"
#define BUST_BT_TX_UUID "7a2f3c21-5b4d-4e8f-9a61-0c2d8b3e4f51"

enum {
	BUST_BT_DEVICES = 24,
	BUST_BT_NAME = 48,
	BUST_BT_GONE_US = 8000000   /* a device not heard from this long leaves the nearby list */
};

typedef enum { BUST_BT_ABSENT = 0, BUST_BT_OFF, BUST_BT_READY } bust_bt_state;

typedef struct {
	char name[BUST_BT_NAME];   /* the player's name the host advertises, else the device's */
	char id[160];              /* the backend's handle: an address ("AA:BB:CC:DD:EE:FF"), an object path, a platform id */
	bool le;                   /* found by its LE advertisement */
	bool classic;              /* found by an inquiry with the game's SDP record */
	s16 rssi;                  /* the signal, dBm (0 unknown): the nearer first */
	u64 seen_us;               /* last heard (the backend's clock) */
} bust_bt_device;

/* Whether the system has Bluetooth and it is on. */
bust_bt_state bust_bt_state_now(void);
/* The player has allowed what Bluetooth needs here (Android: nearby devices, or the location before Android 12); true where
 * nothing is asked. Starting a host or a search asks for it when it is missing, every time. */
bool bust_bt_permitted(void);
/* The backend's name for the screens and the log. */
char const *bust_bt_backend(void);

/* Looking for nearby devices offering the game: start (asking the system's permission where it needs one; false and a
 * reason when it cannot), the devices heard so far (the nearer first; those not heard for BUST_BT_GONE_US dropped), stop. */
bool bust_bt_scan_start(char *why, int cap);
int bust_bt_nearby(bust_bt_device *out, int max);
void bust_bt_scan_stop(void);

/* Offers the game under the player's `name` and waits for a guest (non-blocking). False and a reason when it cannot. */
bool bust_bt_host_start(char const *name, char *why, int cap);
/* The guest's link once one connected (taken once), else NULL. Called every pass while hosting. */
bust_link *bust_bt_host_accept(void);
/* Stops offering the game (an open link stays). */
void bust_bt_host_stop(void);
/* Starts connecting to a nearby device. Called every pass until it gives a link or fails: NULL while under way (*done
 * false), the link (*done true), or NULL with *done true and the reason in why. */
bust_link *bust_bt_connect(bust_bt_device const *d, bool *done, char *why, int cap);
/* Gives up a connection under way. */
void bust_bt_connect_cancel(void);

/* The nearby list's order and its forgetting, shared by the backends: `d` heard now (merged into `list` by id), the list
 * sorted nearer first; those older than BUST_BT_GONE_US at `now` dropped. */
int bust_bt_list_heard(bust_bt_device *list, int count, int max, bust_bt_device const *d);
int bust_bt_list_fresh(bust_bt_device *list, int count, u64 now_us);
/* The bytes of a UTF-8 name's first characters that fit in `max`. */
int bust_bt_name_cut(char const *text, int len, int max);

#endif
