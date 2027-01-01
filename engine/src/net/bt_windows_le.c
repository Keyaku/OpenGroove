/* bt_windows_le.c — Bluetooth LE for netplay on Windows 10 (1703) and later: the game's GATT stream, both sides.
 *
 * Windows gives applications no L2CAP channel, so the stream is the service's two characteristics (net/bt.h): a host here
 * answers PSM with 0, which every guest takes as "no channel"; a guest here does not ask. Hosting: GattServiceProvider
 * serves the three characteristics and advertises the service, the player's name as its service data (13 bytes: what a
 * scan response holds beside a 128-bit UUID); the first client subscribed to TX is the guest, its bytes come as writes to RX and go
 * as notifications to it alone. Joining: BluetoothLEDevice by its address, the service's characteristics, a subscription to
 * TX; the bytes go as writes without response to RX. Each way a chunk is at most the ATT MTU less 3 and the next goes when
 * the system has taken the one before.
 *
 * Every call to the Windows Runtime is made from a thread of this file's (its calls may block, and the main thread's
 * apartment is SDL's), or from the system's in an event; the game's thread only reads and writes the connection's two
 * queues under its lock. An operation is waited for by asking its status. The interfaces: net/winrt_bt.h.
 */
#include "bt.h"

#if BUST_BT_WINSOCK

#include "bt_windows_le.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stream_link.h"
#include "winrt_bt.h"

enum {
	QUEUE = 65536,               /* the bytes a connection holds each way */
	CHUNK = 512,                 /* the most a characteristic's value holds */
	ATT_HEAD = 3,                /* an ATT write's or notification's own bytes */
	CHUNK_LEAST = 20,            /* a chunk at the least MTU, 23 */
	NAME_DATA = 13,              /* the name's bytes in the scan response */
	CALL_MS = 5000,
	CONNECT_MS = 15000,          /* the first call to a device connects: the system gives it up by itself in about 7 s */
	TRIES = 2,                   /* a first connection fails now and then where the next one holds */
	POLL_MS = 20,
	FLUSH_MS = 500,              /* a closed link's last bytes (the session's LEAVE) may still go */
	LINGER_MS = 150
};

static GUID const game_uuid = { 0x7a2f3c1e, 0x5b4d, 0x4e8f, { 0x9a, 0x61, 0x0c, 0x2d, 0x8b, 0x3e, 0x4f, 0x51 } };
static GUID const psm_uuid = { 0x7a2f3c1f, 0x5b4d, 0x4e8f, { 0x9a, 0x61, 0x0c, 0x2d, 0x8b, 0x3e, 0x4f, 0x51 } };
static GUID const rx_uuid = { 0x7a2f3c20, 0x5b4d, 0x4e8f, { 0x9a, 0x61, 0x0c, 0x2d, 0x8b, 0x3e, 0x4f, 0x51 } };
static GUID const tx_uuid = { 0x7a2f3c21, 0x5b4d, 0x4e8f, { 0x9a, 0x61, 0x0c, 0x2d, 0x8b, 0x3e, 0x4f, 0x51 } };
/* game_uuid as an advertisement carries it: its 16 bytes from the last to the first */
static u8 const game_uuid_air[16] = { 0x51, 0x4f, 0x3e, 0x8b, 0x2d, 0x0c, 0x61, 0x9a, 0x8f, 0x4e, 0x4d, 0x5b, 0x1e, 0x3c, 0x2f, 0x7a };

#define CLASS_BT L"Windows.Devices.Bluetooth."
#define CLASS_GATT CLASS_BT L"GenericAttributeProfile."
#define CLASS_ADAPTER CLASS_BT L"BluetoothAdapter"
#define CLASS_DEVICE CLASS_BT L"BluetoothLEDevice"
#define CLASS_PREFERRED CLASS_BT L"BluetoothLEPreferredConnectionParameters"
#define CLASS_WATCHER CLASS_BT L"Advertisement.BluetoothLEAdvertisementWatcher"
#define CLASS_PROVIDER CLASS_GATT L"GattServiceProvider"
#define CLASS_ADVERTISING CLASS_GATT L"GattServiceProviderAdvertisingParameters"
#define CLASS_CHARACTERISTIC CLASS_GATT L"GattLocalCharacteristicParameters"
#define CLASS_BUFFER L"Windows.Storage.Streams.Buffer"

/* ---- the Windows Runtime ---- */

static bust_winrt R;
static bool R_ready;

void bust_le_use(bust_winrt const *const w)
{
	R = *w;
	R_ready = true;
}

/* combase.dll's function `name` into the pointer at `to`. */
static bool load(HMODULE const from, char const *const name, void *const to)
{
	FARPROC const f = GetProcAddress(from, name);
	memcpy(to, &f, sizeof(f));
	return f != NULL;
}

static BOOL CALLBACK load_all(PINIT_ONCE const once, PVOID const arg, PVOID *const context)
{
	(void)once;
	(void)arg;
	(void)context;
	if (R_ready) {
		return TRUE;
	}
	HMODULE const m = LoadLibraryExW(L"combase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	R_ready = m && load(m, "RoInitialize", &R.initialize) && load(m, "RoUninitialize", &R.uninitialize)
		&& load(m, "RoGetActivationFactory", &R.factory) && load(m, "RoActivateInstance", &R.activate)
		&& load(m, "WindowsCreateString", &R.string_make) && load(m, "WindowsDeleteString", &R.string_free)
		&& load(m, "WindowsGetStringRawBuffer", &R.string_text);
	/* the apartment stays for the program's life: an event's last call may come after the last thread here left it */
	HRESULT (WINAPI *stay)(void **cookie);
	static void *cookie;
	if (R_ready && load(m, "CoIncrementMTAUsage", &stay)) {
		stay(&cookie);
	}
	return TRUE;
}

/* The thread into the Windows Runtime's multithreaded apartment; runtime_leave when true. */
static bool runtime_enter(void)
{
	static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
	InitOnceExecuteOnce(&once, load_all, NULL, NULL);
	enum { MULTITHREADED = 1 };
	return R_ready && SUCCEEDED(R.initialize(MULTITHREADED));
}

static void runtime_leave(void) { R.uninitialize(); }

/* Any interface pointer, by its IUnknown. */
static void release(void *const o)
{
	if (o) {
		IInspectable_ *const i = o;
		i->table->Release(i);
	}
}

/* The interface `id` of `o` (released by the caller), NULL without it. */
static void *ask(void *const o, GUID const *const id)
{
	IInspectable_ *const i = o;
	void *out = NULL;
	return i && SUCCEEDED(i->table->QueryInterface(i, id, &out)) ? out : NULL;
}

/* A device, a service and a session keep the connection up until they are closed. */
static void close_object(void *const o)
{
	IClosable *const c = ask(o, &iid_IClosable);
	if (c) {
		WINRT_CALL0(c, Close);
		release(c);
	}
	release(o);
}

static void *class_factory(wchar_t const *const name, GUID const *const id)
{
	void *s = NULL, *out = NULL;
	if (FAILED(R.string_make(name, (UINT32)wcslen(name), &s))) {
		return NULL;
	}
	HRESULT const r = R.factory(s, id, &out);
	R.string_free(s);
	return SUCCEEDED(r) ? out : NULL;
}

static void *class_make(wchar_t const *const name, GUID const *const id)
{
	void *s = NULL, *o = NULL;
	if (FAILED(R.string_make(name, (UINT32)wcslen(name), &s))) {
		return NULL;
	}
	HRESULT const r = R.activate(s, &o);
	R.string_free(s);
	if (FAILED(r) || !o) {
		return NULL;
	}
	void *const out = ask(o, id);
	release(o);
	return out;
}

/* Waits for an operation (released here) and takes its result; false when it failed, ran out of time or `stop` was set. */
static bool await(IAsyncOperation_ *const op, void *const result, DWORD const ms, volatile LONG const *const stop)
{
	IAsyncInfo_ *const info = ask(op, &iid_IAsyncInfo_);
	if (!info) {
		release(op);
		return false;
	}
	ULONGLONG const until = GetTickCount64() + ms;
	int status = WINRT_ASYNC_STARTED;
	int spins = 0;
	while (SUCCEEDED(WINRT_CALL(info, Status, &status)) && status == WINRT_ASYNC_STARTED && GetTickCount64() < until && !(stop && *stop)) {
		enum { SPINS = 50 };   /* most writes are taken at once: no whole tick of the system's clock for each */
		if (spins < SPINS) {
			spins++;
			SwitchToThread();
		} else {
			Sleep(1);
		}
	}
	bool ok = false;
	if (status == WINRT_ASYNC_COMPLETED) {
		ok = SUCCEEDED(WINRT_CALL(op, GetResults, result));
	} else if (status == WINRT_ASYNC_STARTED) {
		WINRT_CALL0(info, Cancel);
	}
	release(info);
	release(op);
	return ok;
}

/* ---- buffers ---- */

static IBuffer *buffer_of(u8 const *const bytes, int const len)
{
	IBufferFactory *const f = class_factory(CLASS_BUFFER, &iid_IBufferFactory);
	if (!f) {
		return NULL;
	}
	IBuffer *b = NULL;
	HRESULT const made = WINRT_CALL(f, Create, (UINT32)len, &b);
	release(f);
	if (FAILED(made) || !b) {
		return NULL;
	}
	IBufferByteAccess *const a = ask(b, &iid_IBufferByteAccess);
	u8 *to = NULL;
	bool const ok = a && SUCCEEDED(a->table->Buffer(a, &to)) && to && SUCCEEDED(WINRT_CALL(b, SetLength, (UINT32)len));
	if (ok) {
		memcpy(to, bytes, (size_t)len);
	}
	release(a);
	if (!ok) {
		release(b);
		return NULL;
	}
	return b;
}

/* The buffer's bytes into `out` (as many as fit); the buffer is released. */
static int buffer_take(IBuffer *const b, u8 *const out, int const cap)
{
	if (!b) {
		return 0;
	}
	UINT32 len = 0;
	u8 *from = NULL;
	IBufferByteAccess *const a = ask(b, &iid_IBufferByteAccess);
	int n = 0;
	if (a && SUCCEEDED(WINRT_CALL(b, Length, &len)) && len > 0 && SUCCEEDED(a->table->Buffer(a, &from)) && from) {
		n = len < (UINT32)cap ? (int)len : cap;
		memcpy(out, from, (size_t)n);
	}
	release(a);
	release(b);
	return n;
}

/* ---- event handlers ---- */

/* An event's handler: the system holds it while the event is registered, and a call under way past that. */
typedef struct {
	winrt_handler h;
	GUID const *id;
	volatile LONG refs;
	void (*call)(void *user, void *args);
	void *user;
	void (*user_free)(void *user);
} handler;

static ULONG STDMETHODCALLTYPE handler_ref(void *const self)
{
	handler *const h = self;
	return (ULONG)InterlockedIncrement(&h->refs);
}

static ULONG STDMETHODCALLTYPE handler_unref(void *const self)
{
	handler *const h = self;
	LONG const left = InterlockedDecrement(&h->refs);
	if (left == 0) {
		if (h->user_free) {
			h->user_free(h->user);
		}
		free(h);
	}
	return (ULONG)left;
}

static HRESULT STDMETHODCALLTYPE handler_ask(void *const self, GUID const *const id, void **const out)
{
	static GUID const unknown = { 0, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
	/* IAgileObject: callable from any thread as it is */
	static GUID const agile = { 0x94ea2b94, 0xe9cc, 0x49e0, { 0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90 } };
	handler const *const h = self;
	if (!IsEqualGUID(id, &unknown) && !IsEqualGUID(id, &agile) && !IsEqualGUID(id, h->id)) {
		*out = NULL;
		return E_NOINTERFACE;
	}
	handler_ref(self);
	*out = self;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE handler_call(void *const self, void *const sender, void *const args)
{
	handler const *const h = self;
	(void)sender;
	if (args) {
		h->call(h->user, args);
	}
	return S_OK;
}

/* A handler with one reference, the caller's; `user_free` (NULL none) when the last one goes. */
static winrt_handler *handler_make(GUID const *const id, void (*const call)(void *, void *), void *const user, void (*const user_free)(void *))
{
	static struct winrt_handler_table const table = { handler_ask, handler_ref, handler_unref, handler_call };
	handler *const h = malloc(sizeof(*h));
	if (!h) {
		return NULL;
	}
	*h = (handler){ { &table }, id, 1, call, user, user_free };
	return &h->h;
}

/* ---- a connection ---- */

/* The two queues between the game's thread and a connection's own. Held by the connection's thread, by the link's pipe and
 * by the event handlers that feed it. */
typedef struct {
	volatile LONG refs;
	CRITICAL_SECTION lock;
	HANDLE wake;                 /* bytes to send, or the link closed */
	u8 in[QUEUE], out[QUEUE];
	int in_len, out_len;
	volatile LONG gone;          /* the other end went */
	volatile LONG closed;        /* the link closed */
	volatile LONG turn_next, turn_now;   /* the host's: its writes are taken in the order their events came */
	char from[128];              /* the host's: the guest's device id, whose writes count ("" none yet) */
	IGattLocalCharacteristic *tx;   /* the host's while it serves: who subscribed */
	char what[96];
} conn;

static volatile LONG S_running;   /* the connections whose threads are at work */

/* The program's end: the links just closed still send their last bytes. */
static void last_bytes(void)
{
	for (int ms = 0; S_running && ms < FLUSH_MS + 2 * LINGER_MS; ms += POLL_MS) {
		Sleep(POLL_MS);
	}
}

static conn *conn_make(void)
{
	static bool asked;
	if (!asked) {
		asked = true;
		atexit(last_bytes);
	}
	conn *const c = calloc(1, sizeof(*c));
	if (!c) {
		return NULL;
	}
	c->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
	if (!c->wake) {
		free(c);
		return NULL;
	}
	c->refs = 1;
	InitializeCriticalSection(&c->lock);
	return c;
}

static conn *conn_ref(conn *const c)
{
	InterlockedIncrement(&c->refs);
	return c;
}

static void conn_unref(void *const user)
{
	conn *const c = user;
	if (c && InterlockedDecrement(&c->refs) == 0) {
		CloseHandle(c->wake);
		DeleteCriticalSection(&c->lock);
		free(c);
	}
}

/* Bytes that came. A queue that cannot take them has lost the stream: the connection is over. */
static void conn_came(conn *const c, u8 const *const bytes, int const len)
{
	EnterCriticalSection(&c->lock);
	if (c->in_len + len <= QUEUE) {
		memcpy(c->in + c->in_len, bytes, (size_t)len);
		c->in_len += len;
	} else {
		InterlockedExchange(&c->gone, 1);
	}
	LeaveCriticalSection(&c->lock);
}

static int pipe_write(void *const user, u8 const *const bytes, int const len)
{
	conn *const c = user;
	if (c->gone) {
		return -1;
	}
	EnterCriticalSection(&c->lock);
	int const room = QUEUE - c->out_len, n = len < room ? len : room;
	memcpy(c->out + c->out_len, bytes, (size_t)n);
	c->out_len += n;
	LeaveCriticalSection(&c->lock);
	SetEvent(c->wake);
	return n;
}

static int pipe_read(void *const user, u8 *const bytes, int const cap)
{
	conn *const c = user;
	EnterCriticalSection(&c->lock);
	int const n = c->in_len < cap ? c->in_len : cap;
	memcpy(bytes, c->in, (size_t)n);
	c->in_len -= n;
	memmove(c->in, c->in + n, (size_t)c->in_len);
	LeaveCriticalSection(&c->lock);
	return n == 0 && c->gone ? -1 : n;
}

static void pipe_close(void *const user)
{
	conn *const c = user;
	InterlockedExchange(&c->closed, 1);
	SetEvent(c->wake);
	conn_unref(c);
}

/* The game's link on the connection. */
static bust_link *conn_link(conn *const c)
{
	bust_stream_pipe const p = { conn_ref(c), pipe_write, pipe_read, pipe_close };
	bust_link *const l = bust_stream_link_pipe(&p, c->what);
	if (!l) {
		pipe_close(c);
	}
	return l;
}

/* Sends what the game queued, on the connection's thread, until the link closes (what is left then goes first, FLUSH_MS at
 * most) or the other end goes. `send` gives a chunk to the system and waits for it; `here` tells whether the other end is
 * still connected; `user` is theirs. */
static void conn_run(conn *const c, int (*const chunk_max)(void *), bool (*const send)(void *, u8 const *, int), bool (*const here)(void *), void *const user)
{
	ULONGLONG closing = 0, looked = 0;
	InterlockedIncrement(&S_running);
	while (!c->gone) {
		ULONGLONG const now = GetTickCount64();
		if (c->closed && !closing) {
			closing = now + FLUSH_MS;
		}
		if (now - looked >= 100) {
			looked = now;
			if (!here(user)) {
				break;
			}
		}
		u8 chunk[CHUNK];
		int const most = chunk_max(user), max = most < CHUNK_LEAST ? CHUNK_LEAST : most > CHUNK ? CHUNK : most;
		EnterCriticalSection(&c->lock);
		int const n = c->out_len < max ? c->out_len : max;
		memcpy(chunk, c->out, (size_t)n);
		c->out_len -= n;
		memmove(c->out, c->out + n, (size_t)c->out_len);
		LeaveCriticalSection(&c->lock);
		if (closing && (n == 0 || now >= closing)) {
			Sleep(LINGER_MS);   /* taken by the system is not sent yet */
			break;
		}
		if (n == 0) {
			WaitForSingleObject(c->wake, POLL_MS);
		} else if (!send(user, chunk, n)) {
			break;
		}
	}
	InterlockedExchange(&c->gone, 1);
	InterlockedDecrement(&S_running);
}

/* ---- strings ---- */

/* A Windows Runtime string as UTF-8 (the string freed), cut to whole characters. */
static void text_take(winrt_string const s, char *const out, int const cap)
{
	out[0] = '\0';
	if (!s) {
		return;
	}
	UINT32 len = 0;
	wchar_t const *const w = R.string_text(s, &len);
	char big[512];
	int const n = len > 0 && len < sizeof(big) / 4 ? WideCharToMultiByte(CP_UTF8, 0, w, (int)len, big, (int)sizeof(big), NULL, NULL) : 0;
	R.string_free(s);
	int const keep = bust_bt_name_cut(big, n, cap - 1);
	memcpy(out, big, (size_t)keep);
	out[keep] = '\0';
}

static void session_id(IGattSession *const s, char *const out, int const cap)
{
	out[0] = '\0';
	IBluetoothDeviceId *id = NULL;
	if (s && SUCCEEDED(WINRT_CALL(s, DeviceId, &id)) && id) {
		winrt_string text = NULL;
		if (SUCCEEDED(WINRT_CALL(id, Id, &text))) {
			text_take(text, out, cap);
		}
		release(id);
	}
}

/* ---- is it there ---- */

/* On a thread of its own: the caller's may be in another apartment. */
static DWORD WINAPI look(LPVOID const arg)
{
	bool *const there = arg;
	if (runtime_enter()) {
		IBluetoothLEDeviceStatics *const s = class_factory(CLASS_DEVICE, &iid_IBluetoothLEDeviceStatics);
		IGattServiceProviderStatics *const p = class_factory(CLASS_PROVIDER, &iid_IGattServiceProviderStatics);
		*there = s && p;   /* the two came with the same Windows as the device's asynchronous calls: 10, 1703 */
		release(s);
		release(p);
		runtime_leave();
	}
	return 0;
}

bool bust_le_there(void)
{
	static bool asked, there;
	if (!asked) {
		asked = true;
		HANDLE const t = CreateThread(NULL, 0, look, &there, 0, NULL);
		if (t) {
			WaitForSingleObject(t, INFINITE);
			CloseHandle(t);
		}
	}
	return there;
}

/* ---- the search ---- */

struct bust_le_search {
	IBluetoothLEAdvertisementWatcher *watcher;
	INT64 token;
};

static bool offers_game(IBluetoothLEAdvertisement *const ad)
{
	IVector_ *v = NULL;
	if (FAILED(WINRT_CALL(ad, ServiceUuids, &v)) || !v) {
		return false;
	}
	UINT32 n = 0;
	WINRT_CALL(v, Size, &n);
	bool found = false;
	for (UINT32 i = 0; i < n && !found; i++) {
		GUID u;
		found = SUCCEEDED(WINRT_CALL(v, GetAt, i, &u)) && IsEqualGUID(&u, &game_uuid);
	}
	release(v);
	return found;
}

/* The player's name in the service data under the game's UUID (Android's hosts, Windows'); false without that section. */
static bool name_data(IBluetoothLEAdvertisement *const ad, char *const name, int const cap)
{
	IVector_ *v = NULL;
	if (FAILED(WINRT_CALL(ad, DataSections, &v)) || !v) {
		return false;
	}
	UINT32 n = 0;
	WINRT_CALL(v, Size, &n);
	bool found = false;
	for (UINT32 i = 0; i < n && !found; i++) {
		IBluetoothLEAdvertisementDataSection *s = NULL;
		if (FAILED(WINRT_CALL(v, GetAt, i, &s)) || !s) {
			continue;
		}
		UINT8 type = 0;
		IBuffer *data = NULL;
		u8 b[256];
		if (SUCCEEDED(WINRT_CALL(s, DataType, &type)) && type == WINRT_AD_SERVICE_DATA_128 && SUCCEEDED(WINRT_CALL(s, Data, &data))) {
			int const len = buffer_take(data, b, (int)sizeof(b)), head = (int)sizeof(game_uuid_air);
			if (len >= head && memcmp(b, game_uuid_air, sizeof(game_uuid_air)) == 0) {
				found = true;
				int const keep = bust_bt_name_cut((char const *)b + head, len - head, cap - 1);
				memcpy(name, b + head, (size_t)keep);
				name[keep] = '\0';
			}
		}
		release(s);
	}
	release(v);
	return found;
}

static bust_le_heard S_heard;   /* the search's, one at a time */

static void on_heard(void *const user, void *const arg)
{
	(void)user;
	IBluetoothLEAdvertisementReceivedEventArgs *const e = arg;
	IBluetoothLEAdvertisement *ad = NULL;
	if (FAILED(WINRT_CALL(e, Advertisement, &ad)) || !ad) {
		return;
	}
	bust_bt_device d = { .le = true };
	bool const game = offers_game(ad), named = name_data(ad, d.name, (int)sizeof(d.name));
	if (!named) {
		winrt_string local = NULL;
		if (SUCCEEDED(WINRT_CALL(ad, LocalName, &local))) {
			text_take(local, d.name, (int)sizeof(d.name));
		}
	}
	release(ad);
	UINT64 address = 0;
	INT16 dbm = 0;
	if ((!game && !d.name[0]) || FAILED(WINRT_CALL(e, BluetoothAddress, &address))) {
		return;
	}
	WINRT_CALL(e, RawSignalStrengthInDBm, &dbm);
	int type = WINRT_ADDRESS_UNSPECIFIED;
	IBluetoothLEAdvertisementReceivedEventArgs2 *const e2 = ask(e, &iid_IBluetoothLEAdvertisementReceivedEventArgs2);
	if (e2) {
		WINRT_CALL(e2, BluetoothAddressType, &type);
		release(e2);
	}
	/* a public address is written as an inquiry's: a device heard both ways is one */
	snprintf(d.id, sizeof(d.id), "%s%012llx", type == WINRT_ADDRESS_PUBLIC ? "" : type == WINRT_ADDRESS_RANDOM ? "r" : "u", (unsigned long long)address);
	d.rssi = (s16)dbm;
	S_heard(&d, !game);
}

/* The machine's radio can do what the caller needs (`host`: the peripheral's role). */
static bool radio_can(bool const host)
{
	IBluetoothAdapterStatics *const s = class_factory(CLASS_ADAPTER, &iid_IBluetoothAdapterStatics);
	IAsyncOperation_ *op = NULL;
	IBluetoothAdapter *a = NULL;
	bool const asked = s && SUCCEEDED(WINRT_CALL(s, GetDefaultAsync, &op)) && op;
	bool const got = asked && await(op, &a, CALL_MS, NULL) && a;
	winrt_bool yes = 0;
	if (got && host) {
		WINRT_CALL(a, IsPeripheralRoleSupported, &yes);
	} else if (got) {
		WINRT_CALL(a, IsCentralRoleSupported, &yes);
	}
	release(a);
	release(s);
	return yes != 0;
}

/* The watcher made and started, its events to on_heard. */
static bool search_start(bust_le_search *const s)
{
	s->watcher = radio_can(false) ? class_make(CLASS_WATCHER, &iid_IBluetoothLEAdvertisementWatcher) : NULL;
	winrt_handler *const h = s->watcher ? handler_make(&iid_heard_handler, on_heard, NULL, NULL) : NULL;
	if (!h) {
		return false;
	}
	WINRT_CALL(s->watcher, SetScanningMode, WINRT_SCAN_ACTIVE);
	bool const on = SUCCEEDED(WINRT_CALL(s->watcher, Received, h, &s->token)) && SUCCEEDED(WINRT_CALL0(s->watcher, Start));
	handler_unref(h);
	return on;
}

bust_le_search *bust_le_search_begin(bust_le_heard const heard)
{
	if (!runtime_enter()) {
		return NULL;
	}
	S_heard = heard;
	bust_le_search *const s = calloc(1, sizeof(*s));
	if (s && search_start(s)) {
		return s;
	}
	if (s) {
		release(s->watcher);
	}
	free(s);
	runtime_leave();
	return NULL;
}

void bust_le_search_end(bust_le_search *const s)
{
	WINRT_CALL(s->watcher, RemoveReceived, s->token);
	WINRT_CALL0(s->watcher, Stop);
	release(s->watcher);
	free(s);
	runtime_leave();
}

/* ---- joining ---- */

typedef struct {
	IBluetoothLEDevice *device;
	IInspectable_ *service;
	IGattSession *session;
	IInspectable_ *fast;         /* the request for a short connection interval, which holds while it is open */
	IGattCharacteristic *rx, *tx;
	INT64 token;
	bool listening;
} remote;

/* One attempt, shared by the game's thread and its own. */
typedef struct {
	volatile LONG refs;
	volatile LONG stop;          /* given up */
	volatile LONG done;
	char why[96];
	u64 address;
	int type;
	conn *c;
} attempt;

static attempt *J;   /* the one under way */

static void attempt_unref(attempt *const a)
{
	if (InterlockedDecrement(&a->refs) == 0) {
		conn_unref(a->c);
		free(a);
	}
}

static void on_notified(void *const user, void *const arg)
{
	IGattValueChangedEventArgs *const e = arg;
	IBuffer *b = NULL;
	u8 bytes[CHUNK];
	if (SUCCEEDED(WINRT_CALL(e, CharacteristicValue, &b))) {
		int const n = buffer_take(b, bytes, CHUNK);
		conn_came(user, bytes, n);
	}
}

static int remote_chunk(void *const user)
{
	remote const *const r = user;
	UINT16 mtu = 0;
	if (r->session) {
		WINRT_CALL(r->session, MaxPduSize, &mtu);
	}
	return (int)mtu - ATT_HEAD;
}

static bool remote_send(void *const user, u8 const *const bytes, int const len)
{
	remote const *const r = user;
	IBuffer *const b = buffer_of(bytes, len);
	IAsyncOperation_ *op = NULL;
	int status = WINRT_GATT_UNREACHABLE;
	bool const ok = b && SUCCEEDED(WINRT_CALL(r->rx, WriteValueWithOptionAsync, b, WINRT_WRITE_WITHOUT_RESPONSE, &op)) && op
		&& await(op, &status, CALL_MS, NULL);
	release(b);
	return ok && status == WINRT_GATT_SUCCESS;
}

static bool remote_here(void *const user)
{
	remote const *const r = user;
	int status = 0;
	return SUCCEEDED(WINRT_CALL(r->device, ConnectionStatus, &status)) && status == 1;
}

static void remote_close(remote *const r)
{
	if (r->listening) {
		WINRT_CALL(r->tx, RemoveValueChanged, r->token);
	}
	release(r->rx);
	release(r->tx);
	close_object(r->fast);
	close_object(r->session);
	close_object(r->service);
	close_object(r->device);
	*r = (remote){ 0 };
}

static bool remote_device(attempt const *const a, remote *const r)
{
	IAsyncOperation_ *op = NULL;
	if (a->type == WINRT_ADDRESS_UNSPECIFIED) {
		IBluetoothLEDeviceStatics *const s = class_factory(CLASS_DEVICE, &iid_IBluetoothLEDeviceStatics);
		if (s) {
			WINRT_CALL(s, FromBluetoothAddressAsync, a->address, &op);
		}
		release(s);
	} else {
		IBluetoothLEDeviceStatics2 *const s = class_factory(CLASS_DEVICE, &iid_IBluetoothLEDeviceStatics2);
		if (s) {
			WINRT_CALL(s, FromBluetoothAddressWithBluetoothAddressTypeAsync, a->address, a->type, &op);
		}
		release(s);
	}
	return op && await(op, &r->device, CALL_MS, &a->stop) && r->device;
}

/* Asks for the shortest connection interval (Windows 11: 12.5 ms in place of its usual 30 to 60; an older Windows keeps its
 * own): a message waits for the next one. */
static void remote_hurry(remote *const r)
{
	IBluetoothLEDevice6 *const d = ask(r->device, &iid_IBluetoothLEDevice6);
	IBluetoothLEPreferredConnectionParametersStatics *const s = d ? class_factory(CLASS_PREFERRED, &iid_IBluetoothLEPreferredConnectionParametersStatics) : NULL;
	IInspectable_ *p = NULL;
	if (s && SUCCEEDED(WINRT_CALL(s, ThroughputOptimized, &p)) && p) {
		WINRT_CALL(d, RequestPreferredConnectionParameters, p, &r->fast);
	}
	release(p);
	release(s);
	release(d);
}

/* The game's service on the device (this connects) and its session, kept connected. */
static bool remote_service(attempt const *const a, remote *const r)
{
	IBluetoothLEDevice3 *const d = ask(r->device, &iid_IBluetoothLEDevice3);
	IAsyncOperation_ *op = NULL;
	IGattDeviceServicesResult *res = NULL;
	bool const answered = d && SUCCEEDED(WINRT_CALL(d, GetGattServicesForUuidWithCacheModeAsync, game_uuid, WINRT_UNCACHED, &op)) && op
		&& await(op, &res, CONNECT_MS, &a->stop) && res;
	release(d);
	int status = WINRT_GATT_UNREACHABLE;
	IVector_ *v = NULL;
	UINT32 n = 0;
	if (answered && SUCCEEDED(WINRT_CALL(res, Status, &status)) && status == WINRT_GATT_SUCCESS && SUCCEEDED(WINRT_CALL(res, Services, &v)) && v) {
		WINRT_CALL(v, Size, &n);
		if (n > 0) {
			WINRT_CALL(v, GetAt, 0, &r->service);
		}
	}
	release(v);
	release(res);
	IGattDeviceService3 *const s = ask(r->service, &iid_IGattDeviceService3);
	if (!s) {
		return false;
	}
	if (SUCCEEDED(WINRT_CALL(s, Session, &r->session)) && r->session) {
		WINRT_CALL(r->session, SetMaintainConnection, 1);
	}
	release(s);
	return true;
}

static bool remote_characteristics(attempt const *const a, remote *const r)
{
	IGattDeviceService3 *const s = ask(r->service, &iid_IGattDeviceService3);
	IAsyncOperation_ *op = NULL;
	IGattCharacteristicsResult *res = NULL;
	bool const answered = s && SUCCEEDED(WINRT_CALL(s, GetCharacteristicsWithCacheModeAsync, WINRT_UNCACHED, &op)) && op
		&& await(op, &res, CONNECT_MS, &a->stop) && res;
	release(s);
	int status = WINRT_GATT_UNREACHABLE;
	IVector_ *v = NULL;
	UINT32 n = 0;
	if (answered && SUCCEEDED(WINRT_CALL(res, Status, &status)) && status == WINRT_GATT_SUCCESS && SUCCEEDED(WINRT_CALL(res, Characteristics, &v)) && v) {
		WINRT_CALL(v, Size, &n);
	}
	for (UINT32 i = 0; i < n; i++) {
		IGattCharacteristic *k = NULL;
		GUID u;
		if (FAILED(WINRT_CALL(v, GetAt, i, &k)) || !k) {
			continue;
		}
		IGattCharacteristic **const at = FAILED(WINRT_CALL(k, Uuid, &u)) ? NULL : IsEqualGUID(&u, &rx_uuid) ? &r->rx : IsEqualGUID(&u, &tx_uuid) ? &r->tx : NULL;
		if (at && !*at) {
			*at = k;
		} else {
			release(k);
		}
	}
	release(v);
	release(res);
	return r->rx && r->tx;
}

/* TX's notifications asked for; what they bring goes to the connection from the first one on. */
static bool remote_listen(attempt const *const a, remote *const r)
{
	winrt_handler *const h = handler_make(&iid_notified_handler, on_notified, conn_ref(a->c), conn_unref);
	if (!h) {
		conn_unref(a->c);
		return false;
	}
	r->listening = SUCCEEDED(WINRT_CALL(r->tx, ValueChanged, h, &r->token));
	handler_unref(h);
	IAsyncOperation_ *op = NULL;
	int status = WINRT_GATT_UNREACHABLE;
	return r->listening && SUCCEEDED(WINRT_CALL(r->tx, WriteClientCharacteristicConfigurationDescriptorAsync, WINRT_CCCD_NOTIFY, &op)) && op
		&& await(op, &status, CALL_MS, &a->stop) && status == WINRT_GATT_SUCCESS;
}

static DWORD WINAPI join(LPVOID const arg)
{
	attempt *const a = arg;
	char const *why = "this Windows has no Bluetooth LE";
	remote r = { 0 };
	bool up = false;
	bool const in = runtime_enter();
	for (int k = 0; in && !up && k < TRIES && !a->stop; k++) {
		why = !remote_device(a, &r) ? "the device is gone" : !remote_service(a, &r) ? "the device does not answer"
			: !remote_characteristics(a, &r) ? "the device's game has no way in" : !remote_listen(a, &r) ? "the device's GATT stream did not open" : NULL;
		up = !why;
		if (!up) {
			remote_close(&r);
		}
	}
	conn *const c = conn_ref(a->c);
	bool const taken = up && !a->stop;
	if (taken) {
		remote_hurry(&r);
		bust_log("net: the GATT stream to %s (MTU %d)", c->what, remote_chunk(&r) + ATT_HEAD);
	} else {
		snprintf(a->why, sizeof(a->why), "%s", why ? why : "given up");
		InterlockedExchange(&c->gone, 1);
	}
	InterlockedExchange(&a->done, 1);
	attempt_unref(a);
	if (taken) {
		conn_run(c, remote_chunk, remote_send, remote_here, &r);
	}
	remote_close(&r);
	conn_unref(c);
	if (in) {
		runtime_leave();
	}
	return 0;
}

bool bust_le_join_start(bust_bt_device const *const d)
{
	bust_le_join_cancel();
	attempt *const a = calloc(1, sizeof(*a));
	conn *const c = conn_make();
	if (!a || !c) {
		free(a);
		conn_unref(c);
		return false;
	}
	a->refs = 2;
	a->c = c;
	a->type = d->id[0] == 'r' ? WINRT_ADDRESS_RANDOM : d->id[0] == 'u' ? WINRT_ADDRESS_UNSPECIFIED : WINRT_ADDRESS_PUBLIC;
	a->address = strtoull(d->id + (a->type != WINRT_ADDRESS_PUBLIC), NULL, 16);
	snprintf(c->what, sizeof(c->what), "Bluetooth LE %.40s (GATT)", d->name);
	HANDLE const t = CreateThread(NULL, 0, join, a, 0, NULL);
	if (!t) {
		a->refs = 1;
		attempt_unref(a);
		return false;
	}
	CloseHandle(t);
	J = a;
	return true;
}

bust_link *bust_le_join_poll(bool *const done, char *const why, int const cap)
{
	*done = !J || J->done;
	if (!J || !J->done) {
		return NULL;
	}
	attempt *const a = J;
	J = NULL;
	bust_link *const l = a->why[0] ? NULL : conn_link(a->c);
	if (!l) {
		snprintf(why, (size_t)cap, "%s", a->why[0] ? a->why : "no memory");
	}
	attempt_unref(a);
	return l;
}

void bust_le_join_cancel(void)
{
	if (!J) {
		return;
	}
	attempt *const a = J;
	J = NULL;
	InterlockedExchange(&a->stop, 1);
	InterlockedExchange(&a->c->closed, 1);   /* one made meanwhile closes */
	SetEvent(a->c->wake);
	attempt_unref(a);
}

/* ---- hosting ---- */

typedef struct {
	IGattServiceProvider *provider;
	IGattLocalService *service;
	IGattLocalCharacteristic *psm, *rx, *tx;
	INT64 token;
	bool listening;
	IGattSubscribedClient *guest;
} local;

/* One offer, shared by the game's thread and its own. */
typedef struct {
	volatile LONG refs;
	volatile LONG stop;          /* no longer offered */
	volatile LONG ready;         /* 1 a guest waits to be taken, 2 taken */
	char name[BUST_BT_NAME];
	conn *c;
} offer;

static offer *H;              /* the one on */
static HANDLE H_turn;         /* a mutex: one offer's service on the radio at a time, the last one's guest included */

static void offer_unref(offer *const o)
{
	if (InterlockedDecrement(&o->refs) == 0) {
		conn_unref(o->c);
		free(o);
	}
}

/* The client subscribed to TX whose device is `id`, or the first one when `id` is empty, its device put there (a reference
 * for the caller); NULL none. */
static IGattSubscribedClient *subscribed(IGattLocalCharacteristic *const tx, char *const id, int const cap)
{
	IVector_ *v = NULL;
	UINT32 n = 0;
	if (FAILED(WINRT_CALL(tx, SubscribedClients, &v)) || !v) {
		return NULL;
	}
	WINRT_CALL(v, Size, &n);
	IGattSubscribedClient *found = NULL;
	for (UINT32 i = 0; i < n && !found; i++) {
		IGattSubscribedClient *k = NULL;
		IGattSession *s = NULL;
		char who[128];
		if (FAILED(WINRT_CALL(v, GetAt, i, &k)) || !k) {
			continue;
		}
		WINRT_CALL(k, Session, &s);
		session_id(s, who, (int)sizeof(who));
		release(s);
		if (!id[0] || strcmp(id, who) == 0) {
			snprintf(id, (size_t)cap, "%s", who);
			found = k;
		} else {
			release(k);
		}
	}
	release(v);
	return found;
}

/* Whether the device `from` is the connection's guest: the first subscribed, looked for here while it is not known (its
 * writes can outrun the offer's own look). */
static bool is_guest(conn *const c, char const *const from)
{
	char guest[sizeof(c->from)];
	EnterCriticalSection(&c->lock);
	memcpy(guest, c->from, sizeof(guest));
	IGattLocalCharacteristic *const tx = guest[0] ? NULL : c->tx;
	if (tx) {
		tx->table->AddRef(tx);
	}
	LeaveCriticalSection(&c->lock);
	if (tx) {
		release(subscribed(tx, guest, (int)sizeof(guest)));
		release(tx);
		EnterCriticalSection(&c->lock);
		if (!c->from[0]) {
			memcpy(c->from, guest, sizeof(c->from));
		}
		memcpy(guest, c->from, sizeof(guest));
		LeaveCriticalSection(&c->lock);
	}
	return guest[0] && strcmp(guest, from) == 0;
}

/* A write to RX: the guest's bytes; any other device's are answered and dropped. */
static void on_written(void *const user, void *const arg)
{
	conn *const c = user;
	IGattWriteRequestedEventArgs *const e = arg;
	IDeferral *later = NULL;
	IAsyncOperation_ *op = NULL;
	IGattWriteRequest *w = NULL;
	IGattSession *s = NULL;
	char from[sizeof(c->from)];
	LONG const turn = InterlockedIncrement(&c->turn_next) - 1;
	WINRT_CALL(e, GetDeferral, &later);
	WINRT_CALL(e, Session, &s);
	session_id(s, from, (int)sizeof(from));
	release(s);
	bool const got = SUCCEEDED(WINRT_CALL(e, GetRequestAsync, &op)) && op && await(op, &w, CALL_MS, NULL) && w;
	while (c->turn_now != turn) {   /* each ends within CALL_MS */
		Sleep(1);
	}
	if (got) {
		IBuffer *b = NULL;
		u8 bytes[CHUNK];
		int const n = SUCCEEDED(WINRT_CALL(w, Value, &b)) ? buffer_take(b, bytes, CHUNK) : 0;
		if (is_guest(c, from)) {
			conn_came(c, bytes, n);
		}
		InterlockedIncrement(&c->turn_now);
		int option = WINRT_WRITE_WITHOUT_RESPONSE;
		if (SUCCEEDED(WINRT_CALL(w, Option, &option)) && option == WINRT_WRITE_WITH_RESPONSE) {
			WINRT_CALL0(w, Respond);
		}
		release(w);
	} else {
		if (is_guest(c, from)) {   /* a hole in the guest's stream */
			InterlockedExchange(&c->gone, 1);
		}
		InterlockedIncrement(&c->turn_now);
	}
	if (later) {
		WINRT_CALL0(later, Complete);
		release(later);
	}
}

static IGattLocalCharacteristic *characteristic(local const *const l, GUID const uuid, UINT32 const properties, IBuffer *const value)
{
	IGattLocalCharacteristicParameters *const p = class_make(CLASS_CHARACTERISTIC, &iid_IGattLocalCharacteristicParameters);
	if (!p) {
		return NULL;
	}
	IAsyncOperation_ *op = NULL;
	IGattLocalCharacteristicResult *res = NULL;
	IGattLocalCharacteristic *k = NULL;
	enum { PLAIN = 0 };   /* no pairing asked for: the session encrypts */
	WINRT_CALL(p, SetCharacteristicProperties, properties);
	WINRT_CALL(p, SetReadProtectionLevel, PLAIN);
	WINRT_CALL(p, SetWriteProtectionLevel, PLAIN);
	if (value) {
		WINRT_CALL(p, SetStaticValue, value);
	}
	if (SUCCEEDED(WINRT_CALL(l->service, CreateCharacteristicAsync, uuid, p, &op)) && op && await(op, &res, CALL_MS, NULL) && res) {
		int error = 1;
		if (SUCCEEDED(WINRT_CALL(res, Error, &error)) && error == 0) {
			WINRT_CALL(res, Characteristic, &k);
		}
		release(res);
	}
	release(p);
	return k;
}

static bool local_service(local *const l, conn *const c)
{
	IGattServiceProviderStatics *const s = class_factory(CLASS_PROVIDER, &iid_IGattServiceProviderStatics);
	IAsyncOperation_ *op = NULL;
	IGattServiceProviderResult *res = NULL;
	int error = 1;
	if (s && SUCCEEDED(WINRT_CALL(s, CreateAsync, game_uuid, &op)) && op && await(op, &res, CALL_MS, NULL) && res
		&& SUCCEEDED(WINRT_CALL(res, Error, &error)) && error == 0) {
		WINRT_CALL(res, ServiceProvider, &l->provider);
	}
	release(res);
	release(s);
	if (!l->provider || FAILED(WINRT_CALL(l->provider, Service, &l->service)) || !l->service) {
		bust_log("net: Windows refused the game's GATT service (%d)", error);
		return false;
	}
	u8 const no_channel[2] = { 0, 0 };
	IBuffer *const none = buffer_of(no_channel, (int)sizeof(no_channel));
	l->psm = none ? characteristic(l, psm_uuid, WINRT_PROP_READ, none) : NULL;
	release(none);
	l->rx = characteristic(l, rx_uuid, WINRT_PROP_WRITE | WINRT_PROP_WRITE_WITHOUT_RESPONSE, NULL);
	l->tx = characteristic(l, tx_uuid, WINRT_PROP_NOTIFY, NULL);
	EnterCriticalSection(&c->lock);
	c->tx = l->tx;
	LeaveCriticalSection(&c->lock);
	winrt_handler *const h = handler_make(&iid_written_handler, on_written, conn_ref(c), conn_unref);
	if (!h) {
		conn_unref(c);
		return false;
	}
	l->listening = l->rx && SUCCEEDED(WINRT_CALL(l->rx, WriteRequested, h, &l->token));
	handler_unref(h);
	return l->psm && l->tx && l->listening;
}

/* On the air, with the player's name or (refused, or an older Windows) without it. The status follows the calls late: an
 * "aborted" just after a start may be the last one's, and a start not told of in time may have been made all the same. */
static bool local_advertise(local const *const l, char const *const name, volatile LONG const *const stop)
{
	for (int with_name = 1; with_name >= 0 && !*stop; with_name--) {
		IGattServiceProviderAdvertisingParameters *const p = class_make(CLASS_ADVERTISING, &iid_IGattServiceProviderAdvertisingParameters);
		if (!p) {
			return false;
		}
		WINRT_CALL(p, SetIsConnectable, 1);
		WINRT_CALL(p, SetIsDiscoverable, 1);
		if (with_name) {
			IGattServiceProviderAdvertisingParameters2 *const p2 = ask(p, &iid_IGattServiceProviderAdvertisingParameters2);
			IBuffer *const b = p2 ? buffer_of((u8 const *)name, bust_bt_name_cut(name, (int)strlen(name), NAME_DATA)) : NULL;
			if (b) {
				WINRT_CALL(p2, SetServiceData, b);
			}
			release(b);
			release(p2);
		}
		HRESULT const started = WINRT_CALL(l->provider, StartAdvertisingWithParameters, p);
		release(p);
		enum { START_MS = 3000, STALE_MS = 500 };
		int status = 0;
		bool aborted = false;
		for (int ms = 0; SUCCEEDED(started) && !aborted && ms < START_MS && !*stop; ms += POLL_MS) {
			WINRT_CALL(l->provider, AdvertisementStatus, &status);
			if (status == WINRT_ADVERT_STARTED || status == WINRT_ADVERT_STARTED_IN_PART) {
				bust_log("net: offering the game over Bluetooth LE%s", with_name && status == WINRT_ADVERT_STARTED ? "" : " (without the player's name)");
				return true;
			}
			aborted = status == WINRT_ADVERT_ABORTED && ms >= STALE_MS;
			Sleep(POLL_MS);
		}
		if (SUCCEEDED(started) && !aborted && !with_name && !*stop) {
			bust_log("net: the Bluetooth LE offer is not confirmed (status %d)", status);
			return true;
		}
		WINRT_CALL0(l->provider, StopAdvertising);
	}
	return false;
}

/* The guest: the device whose writes came, or the first one subscribed, kept in l->guest. */
static bool local_guest(local *const l, conn *const c)
{
	char id[sizeof(c->from)];
	EnterCriticalSection(&c->lock);
	memcpy(id, c->from, sizeof(id));
	LeaveCriticalSection(&c->lock);
	l->guest = subscribed(l->tx, id, (int)sizeof(id));
	EnterCriticalSection(&c->lock);
	if (l->guest && !c->from[0]) {
		memcpy(c->from, id, sizeof(c->from));
	}
	bool const same = strcmp(c->from, id) == 0;
	LeaveCriticalSection(&c->lock);
	if (!same) {   /* another one wrote meanwhile: it is the guest, at the next look */
		release(l->guest);
		l->guest = NULL;
	}
	return l->guest != NULL;
}

static int local_chunk(void *const user)
{
	local const *const l = user;
	UINT16 n = 0;
	WINRT_CALL(l->guest, MaxNotificationSize, &n);
	return n;
}

static bool local_send(void *const user, u8 const *const bytes, int const len)
{
	local const *const l = user;
	IBuffer *const b = buffer_of(bytes, len);
	IAsyncOperation_ *op = NULL;
	IGattClientNotificationResult *res = NULL;
	int status = WINRT_GATT_UNREACHABLE;
	if (b && SUCCEEDED(WINRT_CALL(l->tx, NotifyValueForSubscribedClientAsync, b, l->guest, &op)) && op && await(op, &res, CALL_MS, NULL) && res) {
		WINRT_CALL(res, Status, &status);
	}
	release(res);
	release(b);
	return status == WINRT_GATT_SUCCESS;
}

/* The guest is still among the subscribed. */
static bool local_here(void *const user)
{
	local const *const l = user;
	IGattSession *s = NULL;
	char id[128];
	WINRT_CALL(l->guest, Session, &s);
	session_id(s, id, (int)sizeof(id));
	release(s);
	IGattSubscribedClient *const k = id[0] ? subscribed(l->tx, id, (int)sizeof(id)) : NULL;
	release(k);
	return k != NULL;
}

static void local_close(local *const l, conn *const c)
{
	if (l->listening) {
		WINRT_CALL(l->rx, RemoveWriteRequested, l->token);
	}
	EnterCriticalSection(&c->lock);
	c->tx = NULL;
	LeaveCriticalSection(&c->lock);
	release(l->guest);
	release(l->psm);
	release(l->rx);
	release(l->tx);
	release(l->service);
	release(l->provider);
}

/* The offer on the radio until it is stopped, then the guest's connection until it ends. */
static void offer_run(offer *const o)
{
	local l = { 0 };
	bool const on = radio_can(true) && local_service(&l, o->c) && local_advertise(&l, o->name, &o->stop);
	if (!on && !o->stop) {
		bust_log("net: no LE offer: this radio, or its driver, cannot be a peripheral");
	}
	while (on && !o->stop && !local_guest(&l, o->c)) {
		Sleep(POLL_MS);
	}
	bool const guest = l.guest != NULL;
	if (guest) {
		bust_log("net: a Bluetooth LE guest subscribed (the GATT stream)");
		InterlockedCompareExchange(&o->ready, 1, 0);
	}
	while (guest && !o->stop && !o->c->closed) {   /* the game stops the offer once it has taken the guest */
		if (o->ready == 2) {
			break;
		}
		Sleep(1);
	}
	if (guest && o->ready == 2) {
		conn_run(o->c, local_chunk, local_send, local_here, &l);
		bust_log("net: the Bluetooth LE guest's connection ended (%s)", o->c->closed ? "closed here" : "the guest went");
	}
	if (l.provider) {   /* not before: the start is what publishes the service, the guest's own included */
		WINRT_CALL0(l.provider, StopAdvertising);
	}
	InterlockedExchange(&o->c->gone, 1);
	local_close(&l, o->c);
}

static DWORD WINAPI host(LPVOID const arg)
{
	offer *const o = arg;
	WaitForSingleObject(H_turn, INFINITE);
	if (!o->stop && runtime_enter()) {
		offer_run(o);
		runtime_leave();
	}
	ReleaseMutex(H_turn);
	offer_unref(o);
	return 0;
}

bool bust_le_host_start(char const *const name)
{
	if (H) {
		return true;
	}
	if (!H_turn) {
		H_turn = CreateMutexW(NULL, FALSE, NULL);
	}
	offer *const o = calloc(1, sizeof(*o));
	conn *const c = conn_make();
	if (!H_turn || !o || !c) {
		free(o);
		conn_unref(c);
		return false;
	}
	o->refs = 2;
	o->c = c;
	snprintf(o->name, sizeof(o->name), "%s", name && name[0] ? name : "PLAYER");
	snprintf(c->what, sizeof(c->what), "Bluetooth LE (GATT)");
	HANDLE const t = CreateThread(NULL, 0, host, o, 0, NULL);
	if (!t) {
		o->refs = 1;
		offer_unref(o);
		return false;
	}
	CloseHandle(t);
	H = o;
	return true;
}

bust_link *bust_le_host_accept(void)
{
	if (!H || H->ready != 1) {
		return NULL;
	}
	bust_link *const l = conn_link(H->c);
	InterlockedExchange(&H->ready, 2);
	return l;
}

void bust_le_host_stop(void)
{
	if (!H) {
		return;
	}
	offer *const o = H;
	H = NULL;
	InterlockedExchange(&o->stop, 1);
	offer_unref(o);
}

#endif
