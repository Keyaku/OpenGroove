/* bt_windows.c — Bluetooth for netplay on Windows: Winsock's RFCOMM sockets (AF_BTH), classic only.
 *
 * Hosting: an RFCOMM socket bound to any channel, listening, its SDP record published under the game's UUID with the
 * player's name as the service's (WSASetService: the system's stack answers the other device's SDP search), and the radio
 * made discoverable while it hosts (BluetoothEnableDiscovery, put back after). Joining: a thread runs inquiries
 * (WSALookupService over NS_BTH with LUP_FLUSHCACHE) and asks each phone and computer found for the game's service (an SDP
 * search under the UUID, its instance name the host's player); the connect goes to the device's address with the service
 * class UUID and no channel: the stack finds the channel through SDP. The socket becomes a stream link.
 *
 * LE is not here: the toolchain's headers (mingw-w64) carry no GATT server (GattServiceProvider) and no GATT service
 * enumeration, so a Windows device meets the others over classic Bluetooth, which Linux and Android hosts offer too.
 * .claude/docs/engine/NETPLAY.md "Bluetooth".
 */
#include "bt.h"

#if BUST_BT_WINSOCK

#include <winsock2.h>
#include <ws2bth.h>
#include <bthdef.h>
#include <bluetoothapis.h>
#include <stdio.h>
#include <string.h>

#include "sock.h"
#include "stream_link.h"

/* BUST_BT_UUID as Windows' GUID. */
static GUID const game_guid = { 0x7a2f3c1e, 0x5b4d, 0x4e8f, { 0x9a, 0x61, 0x0c, 0x2d, 0x8b, 0x3e, 0x4f, 0x51 } };

enum { KEEP_US = 25000000 };   /* a device an inquiry found stays listed this long (an inquiry takes about 10 s) */

static struct {
	SOCKET listener;
	bool published;
	WSAQUERYSETW record;
	CSADDR_INFO csa;
	SOCKADDR_BTH local;
	wchar_t name[BUST_BT_NAME];
	bool discoverable_set;
	/* the search's thread and what it found */
	HANDLE thread;
	volatile LONG searching;
	CRITICAL_SECTION lock;
	bool lock_made;
	bust_bt_device heard[BUST_BT_DEVICES];
	int heard_count;
} W = { .listener = INVALID_SOCKET };

static u64 now_us(void)
{
	static LARGE_INTEGER freq;
	if (!freq.QuadPart) {
		QueryPerformanceFrequency(&freq);
	}
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return (u64)(t.QuadPart / freq.QuadPart) * 1000000u + (u64)(t.QuadPart % freq.QuadPart) * 1000000u / (u64)freq.QuadPart;
}

bool bust_bt_permitted(void) { return true; }   /* nothing asked here before a host or a search */

bust_bt_state bust_bt_state_now(void)
{
	if (!bust_sock_init()) {
		return BUST_BT_ABSENT;
	}
	SOCKET const s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
	if (s == INVALID_SOCKET) {
		return BUST_BT_ABSENT;
	}
	/* a radio that is off refuses the bind */
	SOCKADDR_BTH a;
	memset(&a, 0, sizeof(a));
	a.addressFamily = AF_BTH;
	a.port = BT_PORT_ANY;
	bool const on = bind(s, (struct sockaddr *)&a, sizeof(a)) == 0;
	closesocket(s);
	return on ? BUST_BT_READY : BUST_BT_OFF;
}

char const *bust_bt_backend(void) { return "Winsock (RFCOMM)"; }

/* ---- searching ---- */

/* The game's service on a device (an SDP search under its UUID): the service's name (the host's player) into `name`. */
static bool offers(BTH_ADDR const addr, char *const name, int const cap)
{
	wchar_t ctx[32];
	_snwprintf(ctx, 32, L"(%02X:%02X:%02X:%02X:%02X:%02X)", (unsigned)(addr >> 40 & 0xff), (unsigned)(addr >> 32 & 0xff), (unsigned)(addr >> 24 & 0xff),
		(unsigned)(addr >> 16 & 0xff), (unsigned)(addr >> 8 & 0xff), (unsigned)(addr & 0xff));
	ctx[31] = 0;
	WSAQUERYSETW q;
	memset(&q, 0, sizeof(q));
	q.dwSize = sizeof(q);
	q.dwNameSpace = NS_BTH;
	q.lpServiceClassId = (LPGUID)&game_guid;
	q.lpszContext = ctx;
	HANDLE h;
	DWORD const flags = LUP_FLUSHCACHE | LUP_RETURN_NAME;
	if (WSALookupServiceBeginW(&q, flags, &h) != 0) {
		return false;
	}
	union {
		WSAQUERYSETW q;
		char bytes[2048];
	} buf;
	DWORD len = sizeof(buf);
	bool const found = WSALookupServiceNextW(h, flags, &len, &buf.q) == 0;
	if (found && buf.q.lpszServiceInstanceName && buf.q.lpszServiceInstanceName[0]) {
		WideCharToMultiByte(CP_UTF8, 0, buf.q.lpszServiceInstanceName, -1, name, cap, NULL, NULL);
	}
	WSALookupServiceEnd(h);
	return found;
}

/* One inquiry, its phones and computers asked for the game's service. */
static void inquire(void)
{
	WSAQUERYSETW q;
	memset(&q, 0, sizeof(q));
	q.dwSize = sizeof(q);
	q.dwNameSpace = NS_BTH;
	HANDLE h;
	DWORD const flags = LUP_CONTAINERS | LUP_FLUSHCACHE | LUP_RETURN_NAME | LUP_RETURN_ADDR | LUP_RETURN_BLOB;
	if (WSALookupServiceBeginW(&q, flags, &h) != 0) {
		Sleep(1000);
		return;
	}
	union {
		WSAQUERYSETW q;
		char bytes[4096];
	} buf;
	while (W.searching) {
		DWORD len = sizeof(buf);
		if (WSALookupServiceNextW(h, flags, &len, &buf.q) != 0) {
			break;
		}
		WSAQUERYSETW const *const r = &buf.q;
		if (!r->lpcsaBuffer || !r->lpcsaBuffer->RemoteAddr.lpSockaddr) {
			continue;
		}
		BTH_DEVICE_INFO const *const info = r->lpBlob && r->lpBlob->cbSize >= sizeof(BTH_DEVICE_INFO) ? (BTH_DEVICE_INFO const *)r->lpBlob->pBlobData : NULL;
		unsigned const major = info ? (unsigned)GET_COD_MAJOR(info->classOfDevice) : COD_MAJOR_COMPUTER;
		if (major != COD_MAJOR_COMPUTER && major != COD_MAJOR_PHONE) {
			continue;
		}
		BTH_ADDR const addr = ((SOCKADDR_BTH const *)r->lpcsaBuffer->RemoteAddr.lpSockaddr)->btAddr;
		bust_bt_device d;
		memset(&d, 0, sizeof(d));
		if (r->lpszServiceInstanceName) {
			WideCharToMultiByte(CP_UTF8, 0, r->lpszServiceInstanceName, -1, d.name, (int)sizeof(d.name), NULL, NULL);
		}
		char player[BUST_BT_NAME] = "";
		if (!offers(addr, player, (int)sizeof(player))) {
			continue;
		}
		if (player[0] && strcmp(player, "OpenGroove") != 0) {
			snprintf(d.name, sizeof(d.name), "%s", player);
		}
		snprintf(d.id, sizeof(d.id), "%012llx", (unsigned long long)addr);
		d.classic = true;
		d.seen_us = now_us() + KEEP_US;   /* ahead: kept through the next inquiries */
		EnterCriticalSection(&W.lock);
		W.heard_count = bust_bt_list_heard(W.heard, W.heard_count, BUST_BT_DEVICES, &d);
		LeaveCriticalSection(&W.lock);
	}
	WSALookupServiceEnd(h);
}

static DWORD WINAPI search(LPVOID const arg)
{
	(void)arg;
	while (W.searching) {
		inquire();
	}
	return 0;
}

bool bust_bt_scan_start(char *const why, int const cap)
{
	bust_bt_scan_stop();
	if (bust_bt_state_now() != BUST_BT_READY) {
		snprintf(why, (size_t)cap, "Bluetooth is off");
		return false;
	}
	if (!W.lock_made) {
		InitializeCriticalSection(&W.lock);
		W.lock_made = true;
	}
	W.heard_count = 0;
	InterlockedExchange(&W.searching, 1);
	W.thread = CreateThread(NULL, 0, search, NULL, 0, NULL);
	if (!W.thread) {
		InterlockedExchange(&W.searching, 0);
		snprintf(why, (size_t)cap, "no thread for the search");
		return false;
	}
	return true;
}

int bust_bt_nearby(bust_bt_device *const out, int const max)
{
	if (!W.lock_made) {
		return 0;
	}
	EnterCriticalSection(&W.lock);
	W.heard_count = bust_bt_list_fresh(W.heard, W.heard_count, now_us());
	int const k = W.heard_count < max ? W.heard_count : max;
	memcpy(out, W.heard, sizeof(out[0]) * (size_t)k);
	LeaveCriticalSection(&W.lock);
	return k;
}

void bust_bt_scan_stop(void)
{
	if (!W.thread) {
		return;
	}
	InterlockedExchange(&W.searching, 0);
	WaitForSingleObject(W.thread, 15000);   /* an inquiry under way ends within its own time */
	CloseHandle(W.thread);
	W.thread = NULL;
}

/* ---- hosting ---- */

bool bust_bt_host_start(char const *const name, char *const why, int const cap)
{
	if (!bust_sock_init()) {
		snprintf(why, (size_t)cap, "no Winsock");
		return false;
	}
	if (W.listener != INVALID_SOCKET) {
		return true;
	}
	SOCKET const s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
	if (s == INVALID_SOCKET) {
		snprintf(why, (size_t)cap, "no Bluetooth radio");
		return false;
	}
	memset(&W.local, 0, sizeof(W.local));
	W.local.addressFamily = AF_BTH;
	W.local.port = BT_PORT_ANY;
	int len = sizeof(W.local);
	if (bind(s, (struct sockaddr *)&W.local, sizeof(W.local)) != 0 || listen(s, 1) != 0
		|| getsockname(s, (struct sockaddr *)&W.local, &len) != 0 || !bust_sock_nonblocking(s)) {
		closesocket(s);
		snprintf(why, (size_t)cap, "Bluetooth is off");
		return false;
	}
	MultiByteToWideChar(CP_UTF8, 0, name && name[0] ? name : "PLAYER", -1, W.name, BUST_BT_NAME);
	W.name[BUST_BT_NAME - 1] = 0;
	memset(&W.csa, 0, sizeof(W.csa));
	W.csa.LocalAddr.iSockaddrLength = sizeof(SOCKADDR_BTH);
	W.csa.LocalAddr.lpSockaddr = (LPSOCKADDR)&W.local;
	W.csa.iSocketType = SOCK_STREAM;
	W.csa.iProtocol = BTHPROTO_RFCOMM;
	memset(&W.record, 0, sizeof(W.record));
	W.record.dwSize = sizeof(W.record);
	W.record.lpszServiceInstanceName = W.name;   /* the player: the other device lists it */
	W.record.lpServiceClassId = (LPGUID)&game_guid;
	W.record.dwNameSpace = NS_BTH;
	W.record.dwNumberOfCsAddrs = 1;
	W.record.lpcsaBuffer = &W.csa;
	if (WSASetServiceW(&W.record, RNRSERVICE_REGISTER, 0) != 0) {
		closesocket(s);
		snprintf(why, (size_t)cap, "the service record was refused (%d)", WSAGetLastError());
		return false;
	}
	W.published = true;
	W.listener = s;
	if (!BluetoothIsDiscoverable(NULL) && BluetoothEnableDiscovery(NULL, TRUE)) {
		W.discoverable_set = true;   /* the other device's inquiry finds this one while it hosts */
	}
	bust_log("net: Bluetooth service on RFCOMM channel %lu", (unsigned long)W.local.port);
	return true;
}

bust_link *bust_bt_host_accept(void)
{
	if (W.listener == INVALID_SOCKET) {
		return NULL;
	}
	SOCKADDR_BTH from;
	int len = sizeof(from);
	SOCKET const s = accept(W.listener, (struct sockaddr *)&from, &len);
	if (s == INVALID_SOCKET) {
		return NULL;
	}
	bust_sock_nonblocking(s);
	char what[64];
	snprintf(what, sizeof(what), "Bluetooth %012llx", (unsigned long long)from.btAddr);
	return bust_stream_link_socket(s, false, what);
}

void bust_bt_host_stop(void)
{
	if (W.published) {
		WSASetServiceW(&W.record, RNRSERVICE_DELETE, 0);
		W.published = false;
	}
	if (W.listener != INVALID_SOCKET) {
		closesocket(W.listener);
		W.listener = INVALID_SOCKET;
	}
	if (W.discoverable_set) {
		BluetoothEnableDiscovery(NULL, FALSE);
		W.discoverable_set = false;
	}
}

/* ---- joining ---- */

bust_link *bust_bt_connect(bust_bt_device const *const d, bool *const done, char *const why, int const cap)
{
	*done = true;
	if (!bust_sock_init()) {
		snprintf(why, (size_t)cap, "no Winsock");
		return NULL;
	}
	if (!d->classic) {
		snprintf(why, (size_t)cap, "this system reaches devices over classic Bluetooth only");
		return NULL;
	}
	SOCKET const s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM);
	if (s == INVALID_SOCKET) {
		snprintf(why, (size_t)cap, "no Bluetooth radio");
		return NULL;
	}
	SOCKADDR_BTH to;
	memset(&to, 0, sizeof(to));
	to.addressFamily = AF_BTH;
	to.btAddr = (BTH_ADDR)strtoull(d->id, NULL, 16);
	to.serviceClassId = game_guid;   /* the stack finds the channel through SDP */
	to.port = 0;
	bust_sock_nonblocking(s);
	if (connect(s, (struct sockaddr *)&to, sizeof(to)) != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
		snprintf(why, (size_t)cap, "the device does not answer (%d)", WSAGetLastError());
		closesocket(s);
		return NULL;
	}
	char what[64];
	snprintf(what, sizeof(what), "Bluetooth %.40s", d->name);
	return bust_stream_link_socket(s, true, what);   /* the stream link waits for the connect */
}

void bust_bt_connect_cancel(void) {}

#endif
