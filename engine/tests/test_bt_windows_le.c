/* test_bt_windows_le.c — Bluetooth LE on Windows (net/bt_windows_le.c) against a stand-in for the Windows Runtime: a host
 * and a guest in one program, over an imitated radio.
 *
 * The stand-in gives the same interfaces as the system's (net/winrt_bt.h: their order and ids are tools/dev/winrt_check.py's
 * matter), counts its objects, answers an operation only after it was asked a few times, and raises its events on threads
 * of its own. Checked: the search (the name from the scan response, cut to whole characters), the connection, messages both
 * ways in order and in chunks the MTU allows, a stranger's writes kept out, the last message before a close, a second
 * connection on the same program, the failures' reasons, a connect given up, and that no object is left. Built for Windows
 * only; on Linux through Wine (.claude/docs/engine/NETPLAY.md "Bluetooth").
 */
#include <stdio.h>

#include "../src/net/bt.h"
#include "testutil.h"

#if !BUST_BT_WINSOCK

int main(void)
{
	printf("skipped (Windows only)\nOK\n");
	return 0;
}

#else

#include "../src/net/bt_windows_le.h"
#include "../src/net/wire.h"
#include "../src/net/winrt_bt.h"

#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond, ...) do { \
	if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); failures++; } \
} while (0)

/* ---- objects ---- */

enum { FACES = 4, MTU = 100, ITEMS = 4 };

typedef struct object object;
/* An interface pointer: its table first, as COM has it. */
typedef struct {
	void const *table;
	object *owner;
	GUID const *id;
} face;

struct object {
	face f[FACES];
	volatile LONG refs;
	object *held[ITEMS];       /* released with it; a vector's items */
	int count;
	GUID guid;                 /* a characteristic's, or a vector's only item */
	bool guids;                /* the vector holds `guid` */
	int number;                /* an operation's result without an object, a status */
	int polls;                 /* an operation: asked this many times yet before it is done */
	u8 bytes[600];
	UINT32 len, cap;
	wchar_t text[128];
	winrt_handler *handler;
};

static volatile LONG live;   /* the objects there are */

static object *own(void *const self) { return ((face *)self)->owner; }

static ULONG STDMETHODCALLTYPE o_ref(void *const self) { return (ULONG)InterlockedIncrement(&own(self)->refs); }

static void let_go(object *o);

static ULONG STDMETHODCALLTYPE o_unref(void *const self)
{
	object *const o = own(self);
	LONG const left = InterlockedDecrement(&o->refs);
	if (left == 0) {
		for (int i = 0; i < ITEMS; i++) {
			let_go(o->held[i]);
		}
		free(o);
		InterlockedDecrement(&live);
	}
	return (ULONG)left;
}

static void let_go(object *const o)
{
	if (o) {
		o_unref(&o->f[0]);
	}
}

static object *hold(object *const o)
{
	InterlockedIncrement(&o->refs);
	return o;
}

static HRESULT STDMETHODCALLTYPE o_ask(void *const self, GUID const *const id, void **const out)
{
	object *const o = own(self);
	for (int i = 0; i < FACES; i++) {
		if (o->f[i].table && IsEqualGUID(o->f[i].id, id)) {
			hold(o);
			*out = &o->f[i];
			return S_OK;
		}
	}
	*out = NULL;
	return E_NOINTERFACE;
}

#define BASE .QueryInterface = o_ask, .AddRef = o_ref, .Release = o_unref

static object *object_make(void const *const table, GUID const *const id)
{
	object *const o = calloc(1, sizeof(*o));
	if (!o) {
		exit(1);
	}
	o->refs = 1;
	o->f[0] = (face){ table, o, id };
	InterlockedIncrement(&live);
	return o;
}

static void object_add(object *const o, void const *const table, GUID const *const id)
{
	int i = 0;
	while (o->f[i].table) {
		i++;
	}
	o->f[i] = (face){ table, o, id };
}

/* Gives a reference out. */
#define GIVE(out, o) (*(void **)(out) = &hold(o)->f[0], S_OK)

static HRESULT STDMETHODCALLTYPE o_close(void *const self)
{
	(void)self;
	return S_OK;
}
static struct IClosable_table const closable = { BASE, .Close = o_close };

/* ---- operations, vectors, buffers ---- */

static HRESULT STDMETHODCALLTYPE op_status(void *const self, int *const status)
{
	object *const o = own(self);
	*status = o->polls-- > 0 ? WINRT_ASYNC_STARTED : WINRT_ASYNC_COMPLETED;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE op_results(void *const self, void *const result)
{
	object *const o = own(self);
	if (o->count) {
		return o->held[0] ? GIVE(result, o->held[0]) : (*(void **)result = NULL, S_OK);
	}
	*(int *)result = o->number;
	return S_OK;
}
static struct IAsyncOperation__table const op_table = { BASE, .GetResults = op_results };
static struct IAsyncInfo__table const info_table = { BASE, .Status = op_status, .Cancel = o_close, .Close = o_close };

/* An operation that gives `o` (its reference taken over; NULL: nothing) when `is_object`, else `number`. */
static HRESULT op_give(IAsyncOperation_ **const out, bool const is_object, object *const o, int const number, int const polls)
{
	object *const op = object_make(&op_table, &iid_IAsyncOperation_);
	object_add(op, &info_table, &iid_IAsyncInfo_);
	op->held[0] = o;
	op->count = is_object;
	op->number = number;
	op->polls = polls;
	*out = (IAsyncOperation_ *)(void *)&op->f[0];
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE v_at(void *const self, UINT32 const i, void *const item)
{
	object *const o = own(self);
	if (o->guids) {
		memcpy(item, &o->guid, sizeof(o->guid));
		return S_OK;
	}
	return GIVE(item, o->held[i]);
}
static HRESULT STDMETHODCALLTYPE v_size(void *const self, UINT32 *const n)
{
	*n = (UINT32)own(self)->count;
	return S_OK;
}
static struct IVector__table const v_table = { BASE, .GetAt = v_at, .Size = v_size };

static object *vector_make(void) { return object_make(&v_table, &iid_IVector_); }
static void vector_add(object *const v, object *const o) { v->held[v->count++] = hold(o); }

static HRESULT STDMETHODCALLTYPE b_cap(void *const self, UINT32 *const n)
{
	*n = own(self)->cap;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE b_len(void *const self, UINT32 *const n)
{
	*n = own(self)->len;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE b_set_len(void *const self, UINT32 const n)
{
	own(self)->len = n;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE b_bytes(void *const self, unsigned char **const at)
{
	*at = own(self)->bytes;
	return S_OK;
}
static struct IBuffer_table const b_table = { BASE, .Capacity = b_cap, .Length = b_len, .SetLength = b_set_len };
static struct IBufferByteAccess_table const access_table = { o_ask, o_ref, o_unref, b_bytes };

static object *buffer_make(void const *const from, int const len)
{
	object *const b = object_make(&b_table, &iid_IBuffer);
	object_add(b, &access_table, &iid_IBufferByteAccess);
	b->cap = b->len = (UINT32)len;
	if (from) {
		memcpy(b->bytes, from, (size_t)len);
	}
	return b;
}
static HRESULT STDMETHODCALLTYPE bf_create(void *const self, UINT32 const cap, IBuffer **const out)
{
	(void)self;
	object *const b = buffer_make(NULL, (int)cap);
	b->len = 0;
	*out = (IBuffer *)(void *)&b->f[0];
	return S_OK;
}
static struct IBufferFactory_table const bf_table = { BASE, .Create = bf_create };

/* ---- the radio ---- */

static GUID const game = { 0x7a2f3c1e, 0x5b4d, 0x4e8f, { 0x9a, 0x61, 0x0c, 0x2d, 0x8b, 0x3e, 0x4f, 0x51 } };
static u8 const game_air[16] = { 0x51, 0x4f, 0x3e, 0x8b, 0x2d, 0x0c, 0x61, 0x9a, 0x8f, 0x4e, 0x4d, 0x5b, 0x1e, 0x3c, 0x2f, 0x7a };
enum { RX = 0x7a2f3c20, TX = 0x7a2f3c21, PSM = 0x7a2f3c1f };

static struct {
	CRITICAL_SECTION lock;
	bool peripheral;           /* the radio can host */
	bool far_game;             /* the far device offers the game */
	bool slow;                 /* the connection never answers */
	bool on_air;
	u8 name[64];
	int name_len;
	object *rx, *tx, *psm;     /* the host's characteristics (held) */
	winrt_handler *written;
	winrt_handler *notified;   /* the guest's subscription */
	bool subscribed, refuse_name;
	int biggest, psm_value, hurried;
	winrt_handler *heard;
	HANDLE heard_thread, entered;   /* `entered`: a write's handler has begun */
	volatile LONG heard_stop;
} A = { .peripheral = true, .far_game = true, .psm_value = -1 };

static winrt_handler *take_handler(winrt_handler **const at, winrt_handler *const h)
{
	EnterCriticalSection(&A.lock);
	winrt_handler *const was = *at;
	*at = h;
	if (h) {
		h->table->AddRef(h);
	}
	LeaveCriticalSection(&A.lock);
	return was;
}
static void drop_handler(winrt_handler **const at)
{
	winrt_handler *const was = take_handler(at, NULL);
	if (was) {
		was->table->Release(was);
	}
}
static void raise_event(winrt_handler **const at, object *const args)
{
	EnterCriticalSection(&A.lock);
	winrt_handler *const h = *at;
	if (h) {
		h->table->AddRef(h);
	}
	LeaveCriticalSection(&A.lock);
	if (h) {
		h->table->Invoke(h, NULL, &args->f[0]);
		h->table->Release(h);
	}
}

/* ---- the sessions and the host's characteristics ---- */

static HRESULT WINAPI s_make(wchar_t const *const text, UINT32 const len, void **const out)
{
	object *const s = object_make(NULL, NULL);
	memcpy(s->text, text, len * sizeof(wchar_t));
	s->len = len;
	*out = s;
	return S_OK;
}
static HRESULT WINAPI s_free(void *const s)
{
	if (s) {
		free(s);
		InterlockedDecrement(&live);
	}
	return S_OK;
}
static wchar_t const *WINAPI s_text(void *const s, UINT32 *const len)
{
	*len = ((object *)s)->len;
	return ((object *)s)->text;
}

static HRESULT STDMETHODCALLTYPE id_id(void *const self, winrt_string *const out) { return s_make(own(self)->text, (UINT32)wcslen(own(self)->text), out); }
static struct IBluetoothDeviceId_table const id_table = { BASE, .Id = id_id };
static HRESULT STDMETHODCALLTYPE session_device(void *const self, IBluetoothDeviceId **const out)
{
	object *const id = object_make(&id_table, &iid_IBluetoothDeviceId);
	wcscpy(id->text, own(self)->text);
	*out = (IBluetoothDeviceId *)(void *)&id->f[0];
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE session_keep(void *const self, winrt_bool const on)
{
	(void)self;
	return on ? S_OK : E_FAIL;
}
static HRESULT STDMETHODCALLTYPE session_mtu(void *const self, UINT16 *const n)
{
	(void)self;
	*n = MTU;
	return S_OK;
}
static struct IGattSession_table const session_table = { BASE, .DeviceId = session_device, .SetMaintainConnection = session_keep, .MaxPduSize = session_mtu };
static object *session_make(wchar_t const *const who)
{
	object *const s = object_make(&session_table, &iid_IGattSession);
	object_add(s, &closable, &iid_IClosable);
	wcscpy(s->text, who);
	return s;
}
static HRESULT STDMETHODCALLTYPE has_session(void *const self, IGattSession **const out)
{
	*out = (IGattSession *)(void *)&session_make(own(self)->text)->f[0];
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE client_max(void *const self, UINT16 *const n)
{
	(void)self;
	*n = MTU - 3;
	return S_OK;
}
static struct IGattSubscribedClient_table const client_table = { BASE, .Session = has_session, .MaxNotificationSize = client_max };
static HRESULT STDMETHODCALLTYPE tx_clients(void *const self, IVector_ **const out)
{
	(void)self;
	object *const v = vector_make();
	if (A.subscribed) {
		object *const k = object_make(&client_table, &iid_IGattSubscribedClient);
		wcscpy(k->text, L"guest");
		v->held[v->count++] = k;
	}
	*out = (IVector_ *)(void *)&v->f[0];
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE rx_written(void *const self, winrt_handler *const h, INT64 *const token)
{
	(void)self;
	*token = 1;
	take_handler(&A.written, h);
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE rx_unwritten(void *const self, INT64 const token)
{
	(void)self;
	CHECK(token == 1, "the write handler's token");
	drop_handler(&A.written);
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE changed_value(void *const self, IBuffer **const out) { return GIVE(out, own(self)->held[0]); }
static struct IGattValueChangedEventArgs_table const changed_table = { BASE, .CharacteristicValue = changed_value };
static HRESULT STDMETHODCALLTYPE result_status(void *const self, int *const status)
{
	*status = own(self)->number;
	return S_OK;
}
static struct IGattClientNotificationResult_table const notified_table = { BASE, .Status = result_status };
static HRESULT STDMETHODCALLTYPE tx_notify(void *const self, IBuffer *const value, IGattSubscribedClient *const to, IAsyncOperation_ **const out)
{
	(void)self;
	(void)to;
	object *const b = own(value);
	A.biggest = (int)b->len > A.biggest ? (int)b->len : A.biggest;
	object *const e = object_make(&changed_table, &iid_IGattValueChangedEventArgs);
	e->held[0] = buffer_make(b->bytes, (int)b->len);
	raise_event(&A.notified, e);
	let_go(e);
	object *const r = object_make(&notified_table, &iid_IGattClientNotificationResult);
	r->number = A.subscribed ? WINRT_GATT_SUCCESS : WINRT_GATT_UNREACHABLE;
	return op_give(out, true, r, 0, 2);
}
static struct IGattLocalCharacteristic_table const lc_table = { BASE, .SubscribedClients = tx_clients, .WriteRequested = rx_written,
	.RemoveWriteRequested = rx_unwritten, .NotifyValueForSubscribedClientAsync = tx_notify };

static HRESULT STDMETHODCALLTYPE lcp_value(void *const self, IBuffer *const value)
{
	own(self)->held[0] = hold(own(value));
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE lcp_properties(void *const self, UINT32 const properties)
{
	own(self)->number = (int)properties;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE lcp_level(void *const self, int const level)
{
	(void)self;
	return level == 0 ? S_OK : E_FAIL;
}
static struct IGattLocalCharacteristicParameters_table const lcp_table = { BASE, .SetStaticValue = lcp_value, .SetCharacteristicProperties = lcp_properties,
	.SetReadProtectionLevel = lcp_level, .SetWriteProtectionLevel = lcp_level };

static HRESULT STDMETHODCALLTYPE lcr_error(void *const self, int *const error)
{
	(void)self;
	*error = 0;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE lcr_it(void *const self, IGattLocalCharacteristic **const out) { return GIVE(out, own(self)->held[0]); }
static struct IGattLocalCharacteristicResult_table const lcr_table = { BASE, .Characteristic = lcr_it, .Error = lcr_error };
static HRESULT STDMETHODCALLTYPE ls_create(void *const self, GUID const uuid, IGattLocalCharacteristicParameters *const p, IAsyncOperation_ **const out)
{
	(void)self;
	object *const k = object_make(&lc_table, &iid_IGattLocalCharacteristic);
	object const *const with = own(p);
	k->guid = uuid;
	object **const at = uuid.Data1 == RX ? &A.rx : uuid.Data1 == TX ? &A.tx : &A.psm;
	CHECK(uuid.Data1 == PSM ? with->number == 2 : uuid.Data1 == TX ? with->number == 16 : with->number == 12, "a characteristic's properties (%d)", with->number);
	if (uuid.Data1 == PSM && with->held[0]) {
		A.psm_value = with->held[0]->len == 2 ? with->held[0]->bytes[0] | with->held[0]->bytes[1] << 8 : -1;
	}
	let_go(*at);
	*at = hold(k);
	object *const r = object_make(&lcr_table, &iid_IGattLocalCharacteristicResult);
	r->held[0] = k;
	return op_give(out, true, r, 0, 3);
}
static struct IGattLocalService_table const ls_table = { BASE, .CreateCharacteristicAsync = ls_create };

static HRESULT STDMETHODCALLTYPE ap_flag(void *const self, winrt_bool const on)
{
	(void)self;
	return on ? S_OK : E_FAIL;
}
static HRESULT STDMETHODCALLTYPE ap_data(void *const self, IBuffer *const data)
{
	own(self)->held[0] = hold(own(data));
	return S_OK;
}
static struct IGattServiceProviderAdvertisingParameters_table const ap_table = { BASE, .SetIsConnectable = ap_flag, .SetIsDiscoverable = ap_flag };
static struct IGattServiceProviderAdvertisingParameters2_table const ap2_table = { BASE, .SetServiceData = ap_data };

static HRESULT STDMETHODCALLTYPE p_service(void *const self, IGattLocalService **const out)
{
	(void)self;
	*out = (IGattLocalService *)(void *)&object_make(&ls_table, &iid_IGattLocalService)->f[0];
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_status(void *const self, int *const status)
{
	object *const o = own(self);
	*status = o->polls > 0 ? o->count : o->number;   /* a start's outcome is told late: the status before it at first */
	o->polls--;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_start(void *const self, IGattServiceProviderAdvertisingParameters *const p)
{
	object const *const data = own(p)->held[0];
	own(self)->count = own(self)->number;
	own(self)->polls = 4;
	if (data && A.refuse_name) {
		own(self)->number = WINRT_ADVERT_ABORTED;
		return S_OK;
	}
	EnterCriticalSection(&A.lock);
	A.name_len = data ? (int)data->len : 0;
	if (data) {
		memcpy(A.name, data->bytes, data->len);
	}
	A.on_air = true;
	LeaveCriticalSection(&A.lock);
	own(self)->number = WINRT_ADVERT_STARTED;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE p_stop(void *const self)
{
	(void)self;
	A.on_air = false;
	A.subscribed = false;   /* the service is published by the start, and goes with the stop */
	return S_OK;
}
static struct IGattServiceProvider_table const p_table = { BASE, .Service = p_service, .AdvertisementStatus = p_status,
	.StartAdvertisingWithParameters = p_start, .StopAdvertising = p_stop };
static HRESULT STDMETHODCALLTYPE pr_it(void *const self, IGattServiceProvider **const out) { return GIVE(out, own(self)->held[0]); }
static struct IGattServiceProviderResult_table const pr_table = { BASE, .Error = lcr_error, .ServiceProvider = pr_it };
static HRESULT STDMETHODCALLTYPE ps_create(void *const self, GUID const uuid, IAsyncOperation_ **const out)
{
	(void)self;
	CHECK(IsEqualGUID(&uuid, &game), "the service's UUID");
	object *const r = object_make(&pr_table, &iid_IGattServiceProviderResult);
	r->held[0] = object_make(&p_table, &iid_IGattServiceProvider);
	return op_give(out, true, r, 0, 3);
}
static struct IGattServiceProviderStatics_table const ps_table = { BASE, .CreateAsync = ps_create };

/* ---- the guest's view of them ---- */

static HRESULT STDMETHODCALLTYPE w_value(void *const self, IBuffer **const out) { return GIVE(out, own(self)->held[0]); }
static HRESULT STDMETHODCALLTYPE w_option(void *const self, int *const option)
{
	(void)self;
	*option = WINRT_WRITE_WITHOUT_RESPONSE;
	return S_OK;
}
static struct IGattWriteRequest_table const w_table = { BASE, .Value = w_value, .Option = w_option, .Respond = o_close };
static struct IDeferral_table const d_table = { BASE, .Complete = o_close };
static HRESULT STDMETHODCALLTYPE we_later(void *const self, IDeferral **const out)
{
	(void)self;
	SetEvent(A.entered);
	*out = (IDeferral *)(void *)&object_make(&d_table, &iid_IDeferral)->f[0];
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE we_request(void *const self, IAsyncOperation_ **const out)
{
	object *const e = own(self);
	object *const w = object_make(&w_table, &iid_IGattWriteRequest);
	w->held[0] = hold(e->held[0]);
	return op_give(out, true, w, 0, e->number);
}
static struct IGattWriteRequestedEventArgs_table const we_table = { BASE, .Session = has_session, .GetDeferral = we_later, .GetRequestAsync = we_request };

static DWORD WINAPI write_event(LPVOID const arg)
{
	raise_event(&A.written, arg);
	let_go(arg);
	return 0;
}
/* A write reaches the host: each on a thread of its own, the earlier ones' requests the slower to come. */
static void write_from(wchar_t const *const who, void const *const bytes, int const len)
{
	static int k;
	object *const e = object_make(&we_table, &iid_IGattWriteRequestedEventArgs);
	wcscpy(e->text, who);
	e->held[0] = buffer_make(bytes, len);
	e->number = k++ % 3 == 0 ? 60 : 1;
	HANDLE const t = CreateThread(NULL, 0, write_event, e, 0, NULL);
	HANDLE const either[2] = { A.entered, t };
	WaitForMultipleObjects(2, either, FALSE, INFINITE);   /* the system raises them in order */
	CloseHandle(t);
}

static HRESULT STDMETHODCALLTYPE rc_uuid(void *const self, GUID *const uuid)
{
	*uuid = own(self)->guid;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE rc_write(void *const self, IBuffer *const value, int const option, IAsyncOperation_ **const out)
{
	object *const b = own(value);
	CHECK(own(self)->guid.Data1 == RX && option == WINRT_WRITE_WITHOUT_RESPONSE, "the guest writes RX without response");
	A.biggest = (int)b->len > A.biggest ? (int)b->len : A.biggest;
	write_from(L"guest", b->bytes, (int)b->len);
	return op_give(out, false, NULL, WINRT_GATT_SUCCESS, 2);
}
static HRESULT STDMETHODCALLTYPE rc_cccd(void *const self, int const value, IAsyncOperation_ **const out)
{
	CHECK(own(self)->guid.Data1 == TX && value == WINRT_CCCD_NOTIFY, "the guest subscribes to TX");
	A.subscribed = true;
	return op_give(out, false, NULL, WINRT_GATT_SUCCESS, 5);
}
static HRESULT STDMETHODCALLTYPE rc_changed(void *const self, winrt_handler *const h, INT64 *const token)
{
	(void)self;
	*token = 2;
	take_handler(&A.notified, h);
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE rc_unchanged(void *const self, INT64 const token)
{
	(void)self;
	CHECK(token == 2, "the notification handler's token");
	A.subscribed = false;
	drop_handler(&A.notified);
	return S_OK;
}
static struct IGattCharacteristic_table const rc_table = { BASE, .Uuid = rc_uuid, .WriteValueWithOptionAsync = rc_write,
	.WriteClientCharacteristicConfigurationDescriptorAsync = rc_cccd, .ValueChanged = rc_changed, .RemoveValueChanged = rc_unchanged };

static HRESULT STDMETHODCALLTYPE list_it(void *const self, IVector_ **const out) { return GIVE(out, own(self)->held[0]); }
static struct IGattCharacteristicsResult_table const cr_table = { BASE, .Status = result_status, .Characteristics = list_it };
static struct IGattDeviceServicesResult_table const sr_table = { BASE, .Status = result_status, .Services = list_it };
static HRESULT STDMETHODCALLTYPE ds_characteristics(void *const self, int const cache, IAsyncOperation_ **const out)
{
	(void)self;
	(void)cache;
	object *const r = object_make(&cr_table, &iid_IGattCharacteristicsResult), *const v = vector_make();
	r->held[0] = v;
	static unsigned const ids[3] = { PSM, RX, TX };
	for (int i = 0; i < 3; i++) {
		object *const k = object_make(&rc_table, &iid_IGattCharacteristic);
		k->guid = game;
		k->guid.Data1 = ids[i];
		vector_add(v, k);
		let_go(k);
	}
	return op_give(out, true, r, 0, 4);
}
static struct IGattDeviceService3_table const ds_table = { BASE, .Session = has_session, .GetCharacteristicsWithCacheModeAsync = ds_characteristics };

static HRESULT STDMETHODCALLTYPE dev_status(void *const self, int *const status)
{
	(void)self;
	*status = 1;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE dev_services(void *const self, GUID const uuid, int const cache, IAsyncOperation_ **const out)
{
	(void)self;
	(void)cache;
	object *const r = object_make(&sr_table, &iid_IGattDeviceServicesResult), *const v = vector_make();
	r->held[0] = v;
	if (A.far_game && IsEqualGUID(&uuid, &game)) {
		object *const s = object_make(&ds_table, &iid_IGattDeviceService3);
		object_add(s, &closable, &iid_IClosable);
		wcscpy(s->text, L"host");
		vector_add(v, s);
		let_go(s);
	}
	return op_give(out, true, r, 0, A.slow ? 1 << 30 : 20);
}
static HRESULT STDMETHODCALLTYPE dev_hurry(void *const self, void *const parameters, IInspectable_ **const out)
{
	(void)self;
	(void)parameters;
	object *const r = object_make(&closable, &iid_IClosable);
	A.hurried++;
	*out = (IInspectable_ *)(void *)&r->f[0];
	return S_OK;
}
static struct IBluetoothLEDevice_table const dev_table = { BASE, .ConnectionStatus = dev_status };
static struct IBluetoothLEDevice3_table const dev3_table = { BASE, .GetGattServicesForUuidWithCacheModeAsync = dev_services };
static struct IBluetoothLEDevice6_table const dev6_table = { BASE, .RequestPreferredConnectionParameters = dev_hurry };
static HRESULT STDMETHODCALLTYPE dev_from(void *const self, UINT64 const address, int const type, IAsyncOperation_ **const out)
{
	(void)self;
	CHECK(address == 0xc0ffee123456 && type == WINRT_ADDRESS_RANDOM, "the address asked for (%llx, %d)", (unsigned long long)address, type);
	object *const d = object_make(&dev_table, &iid_IBluetoothLEDevice);
	object_add(d, &dev3_table, &iid_IBluetoothLEDevice3);
	object_add(d, &dev6_table, &iid_IBluetoothLEDevice6);
	object_add(d, &closable, &iid_IClosable);
	return op_give(out, true, d, 0, 3);
}
static struct IBluetoothLEDeviceStatics_table const devs_table = { BASE };
static struct IBluetoothLEDeviceStatics2_table const devs2_table = { BASE, .FromBluetoothAddressWithBluetoothAddressTypeAsync = dev_from };
static HRESULT STDMETHODCALLTYPE fast_it(void *const self, IInspectable_ **const out)
{
	(void)self;
	*out = (IInspectable_ *)(void *)&object_make(&closable, &iid_IClosable)->f[0];
	return S_OK;
}
static struct IBluetoothLEPreferredConnectionParametersStatics_table const fast_table = { BASE, .ThroughputOptimized = fast_it };

/* ---- the radio's adapter and the search ---- */

static HRESULT STDMETHODCALLTYPE ad_host(void *const self, winrt_bool *const yes)
{
	(void)self;
	*yes = A.peripheral;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE ad_guest(void *const self, winrt_bool *const yes)
{
	(void)self;
	*yes = 1;
	return S_OK;
}
static struct IBluetoothAdapter_table const ad_table = { BASE, .IsPeripheralRoleSupported = ad_host, .IsCentralRoleSupported = ad_guest };
static HRESULT STDMETHODCALLTYPE ads_default(void *const self, IAsyncOperation_ **const out)
{
	(void)self;
	return op_give(out, true, object_make(&ad_table, &iid_IBluetoothAdapter), 0, 2);
}
static struct IBluetoothAdapterStatics_table const ads_table = { BASE, .GetDefaultAsync = ads_default };

static HRESULT STDMETHODCALLTYPE sec_type(void *const self, UINT8 *const type)
{
	(void)self;
	*type = 0x21;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE sec_data(void *const self, IBuffer **const out) { return GIVE(out, own(self)->held[0]); }
static struct IBluetoothLEAdvertisementDataSection_table const sec_table = { BASE, .DataType = sec_type, .Data = sec_data };
static HRESULT STDMETHODCALLTYPE av_name(void *const self, winrt_string *const out)
{
	(void)self;
	*out = NULL;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE av_uuids(void *const self, IVector_ **const out)
{
	object *const v = vector_make();
	v->guids = true;
	v->guid = game;
	v->count = own(self)->number;   /* the advertisement carries the UUID, the scan response does not */
	*out = (IVector_ *)(void *)&v->f[0];
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE av_sections(void *const self, IVector_ **const out)
{
	object *const v = vector_make();
	if (own(self)->held[0]) {
		vector_add(v, own(self)->held[0]);
	}
	*out = (IVector_ *)(void *)&v->f[0];
	return S_OK;
}
static struct IBluetoothLEAdvertisement_table const av_table = { BASE, .LocalName = av_name, .ServiceUuids = av_uuids, .DataSections = av_sections };
static HRESULT STDMETHODCALLTYPE he_dbm(void *const self, INT16 *const dbm)
{
	(void)self;
	*dbm = -47;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE he_address(void *const self, UINT64 *const address)
{
	(void)self;
	*address = 0xc0ffee123456;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE he_type(void *const self, int *const type)
{
	(void)self;
	*type = WINRT_ADDRESS_RANDOM;
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE he_ad(void *const self, IBluetoothLEAdvertisement **const out) { return GIVE(out, own(self)->held[0]); }
static struct IBluetoothLEAdvertisementReceivedEventArgs_table const he_table = { BASE, .RawSignalStrengthInDBm = he_dbm, .BluetoothAddress = he_address,
	.Advertisement = he_ad };
static struct IBluetoothLEAdvertisementReceivedEventArgs2_table const he2_table = { BASE, .BluetoothAddressType = he_type };

static void advertise(bool const response)
{
	object *const e = object_make(&he_table, &iid_IBluetoothLEAdvertisementReceivedEventArgs);
	object_add(e, &he2_table, &iid_IBluetoothLEAdvertisementReceivedEventArgs2);
	object *const av = e->held[0] = object_make(&av_table, &iid_IBluetoothLEAdvertisement);
	av->number = !response;
	EnterCriticalSection(&A.lock);
	if (response && A.name_len) {
		object *const s = av->held[0] = object_make(&sec_table, &iid_IBluetoothLEAdvertisementDataSection);
		u8 b[16 + sizeof(A.name)];
		memcpy(b, game_air, 16);
		memcpy(b + 16, A.name, (size_t)A.name_len);
		s->held[0] = buffer_make(b, 16 + A.name_len);
	}
	LeaveCriticalSection(&A.lock);
	raise_event(&A.heard, e);
	let_go(e);
}
static DWORD WINAPI air(LPVOID const arg)
{
	(void)arg;
	while (!A.heard_stop) {
		if (A.on_air) {
			advertise(true);    /* of nobody known yet the first time */
			advertise(false);
		}
		Sleep(5);
	}
	return 0;
}
static HRESULT STDMETHODCALLTYPE wa_mode(void *const self, int const mode)
{
	(void)self;
	return mode == WINRT_SCAN_ACTIVE ? S_OK : E_FAIL;
}
static HRESULT STDMETHODCALLTYPE wa_heard(void *const self, winrt_handler *const h, INT64 *const token)
{
	(void)self;
	*token = 3;
	take_handler(&A.heard, h);
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE wa_unheard(void *const self, INT64 const token)
{
	(void)self;
	CHECK(token == 3, "the search handler's token");
	drop_handler(&A.heard);
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE wa_start(void *const self)
{
	(void)self;
	A.heard_stop = 0;
	A.heard_thread = CreateThread(NULL, 0, air, NULL, 0, NULL);
	return S_OK;
}
static HRESULT STDMETHODCALLTYPE wa_stop(void *const self)
{
	(void)self;
	A.heard_stop = 1;
	WaitForSingleObject(A.heard_thread, INFINITE);
	CloseHandle(A.heard_thread);
	return S_OK;
}
static struct IBluetoothLEAdvertisementWatcher_table const wa_table = { BASE, .SetScanningMode = wa_mode, .Start = wa_start, .Stop = wa_stop,
	.Received = wa_heard, .RemoveReceived = wa_unheard };

/* ---- the runtime's functions ---- */

static volatile LONG apartments;
static HRESULT WINAPI r_in(int const type)
{
	InterlockedIncrement(&apartments);
	return type == 1 ? S_OK : E_FAIL;
}
static void WINAPI r_out(void) { InterlockedDecrement(&apartments); }

static bool ends(wchar_t const *const s, wchar_t const *const end)
{
	size_t const n = wcslen(s), k = wcslen(end);
	return n > k && s[n - k - 1] == L'.' && !wcscmp(s + n - k, end);
}
static HRESULT WINAPI r_factory(void *const name, GUID const *const id, void **const out)
{
	wchar_t const *const s = ((object *)name)->text;
	object *o = NULL;
	if (ends(s, L"BluetoothAdapter")) {
		o = object_make(&ads_table, &iid_IBluetoothAdapterStatics);
	} else if (ends(s, L"BluetoothLEDevice")) {
		o = object_make(&devs_table, &iid_IBluetoothLEDeviceStatics);
		object_add(o, &devs2_table, &iid_IBluetoothLEDeviceStatics2);
	} else if (ends(s, L"BluetoothLEPreferredConnectionParameters")) {
		o = object_make(&fast_table, &iid_IBluetoothLEPreferredConnectionParametersStatics);
	} else if (ends(s, L"GattServiceProvider")) {
		o = object_make(&ps_table, &iid_IGattServiceProviderStatics);
	} else if (ends(s, L"Buffer")) {
		o = object_make(&bf_table, &iid_IBufferFactory);
	}
	if (!o) {
		return E_NOINTERFACE;
	}
	HRESULT const r = o_ask(&o->f[0], id, out);
	let_go(o);
	return r;
}
static HRESULT WINAPI r_activate(void *const name, void **const out)
{
	wchar_t const *const s = ((object *)name)->text;
	object *o = NULL;
	if (ends(s, L"BluetoothLEAdvertisementWatcher")) {
		o = object_make(&wa_table, &iid_IBluetoothLEAdvertisementWatcher);
	} else if (ends(s, L"GattServiceProviderAdvertisingParameters")) {
		o = object_make(&ap_table, &iid_IGattServiceProviderAdvertisingParameters);
		object_add(o, &ap2_table, &iid_IGattServiceProviderAdvertisingParameters2);
	} else if (ends(s, L"GattLocalCharacteristicParameters")) {
		o = object_make(&lcp_table, &iid_IGattLocalCharacteristicParameters);
	}
	*out = o ? &o->f[0] : NULL;
	return o ? S_OK : E_NOINTERFACE;
}

/* ---- the game's side ---- */

static u64 now_us(void) { return GetTickCount64() * 1000; }

static bust_bt_device found;
static volatile LONG found_ads, found_names;
static void heard(bust_bt_device const *const d, bool const named)
{
	if (named) {
		if (found_ads) {
			memcpy(found.name, d->name, sizeof(found.name));
			InterlockedIncrement(&found_names);
		}
		return;
	}
	if (!found_ads) {
		found = *d;
	}
	InterlockedIncrement(&found_ads);
}

/* Waits (pumping both links) until `*flag`, at most `ms`. */
static bool until(volatile LONG const *const flag, int const ms)
{
	ULONGLONG const end = GetTickCount64() + (ULONGLONG)ms;
	while (!*flag && GetTickCount64() < end) {
		Sleep(1);
	}
	return *flag != 0;
}

static bool connect_both(bust_link **const host, bust_link **const guest)
{
	*host = *guest = NULL;
	bool done = false;
	char why[96] = "";
	ULONGLONG const end = GetTickCount64() + 5000;
	while ((!*host || !*guest) && GetTickCount64() < end) {
		if (!*host) {
			*host = bust_bt_host_accept();
			if (*host) {
				bust_bt_host_stop();   /* as the game does */
			}
		}
		if (!*guest && !done) {
			*guest = bust_bt_connect(&found, &done, why, (int)sizeof(why));
		}
		Sleep(1);
	}
	CHECK(*host && *guest, "both ends connected (host %d, guest %d: %s)", *host != NULL, *guest != NULL, why);
	return *host && *guest;
}

/* Messages both ways at once, of every size up to the link's limit: whole, in order. */
static void talk(bust_link *const a, bust_link *const b)
{
	enum { MESSAGES = 150 };
	bust_link *const l[2] = { a, b };
	int sent[2] = { 0, 0 }, got[2] = { 0, 0 };
	ULONGLONG const end = GetTickCount64() + 20000;
	while ((got[0] < MESSAGES || got[1] < MESSAGES) && GetTickCount64() < end && !failures) {
		for (int i = 0; i < 2; i++) {
			u8 m[BUST_NET_LINK_MAX];
			if (sent[i] < MESSAGES) {
				int const len = 1 + sent[i] * 37 % BUST_NET_LINK_MAX;
				memset(m, sent[i] & 0xff, (size_t)len);
								CHECK(bust_link_send(l[i], m, len), "end %d: message %d taken", i, sent[i]);
				sent[i]++;
			}
			bust_link_pump(l[i], now_us());
			for (int n; (n = bust_link_recv(l[i], m, (int)sizeof(m))) > 0; got[i]++) {
				CHECK(n == 1 + got[i] * 37 % BUST_NET_LINK_MAX && m[0] == (got[i] & 0xff) && m[n - 1] == m[0], "end %d: message %d (%d bytes)", i, got[i], n);
			}
		}
		Sleep(1);
	}
	CHECK(got[0] == MESSAGES && got[1] == MESSAGES, "messages arrived: %d at the host, %d at the guest", got[0], got[1]);
}

/* The one that closes sends a last message first; the other receives it, then finds the link closed when it is the host: a
 * host cannot end the radio's connection, so its guest goes by the message (the session's LEAVE), or by the silence. */
static void part(bust_link *const leaver, bust_link *const other, bool const seen)
{
	u8 m[16] = { 99 };
	bust_link_send(leaver, m, 3);
	bust_link_pump(leaver, now_us());
	bust_link_free(leaver);
	bool last = false;
	ULONGLONG const end = GetTickCount64() + 4000;
	while ((seen ? other->state != BUST_LINK_CLOSED : !last) && GetTickCount64() < end) {
		bust_link_pump(other, now_us());
		last |= bust_link_recv(other, m, (int)sizeof(m)) == 3 && m[0] == 99;
		Sleep(1);
	}
	CHECK(last, "the last message came before the close");
	CHECK((other->state == BUST_LINK_CLOSED) == seen, "the other end's state (%d)", other->state);
	bust_link_free(other);
}

/* No object, no thread in the runtime left. */
static void nothing_left(char const *const when)
{
	for (int i = 0; i < 3000 && (live != (A.rx != NULL) + (A.tx != NULL) + (A.psm != NULL) || apartments); i++) {
		Sleep(1);
	}
	CHECK(live == (A.rx != NULL) + (A.tx != NULL) + (A.psm != NULL) && !apartments, "%s: %ld objects, %ld threads left", when, (long)live, (long)apartments);
}

static void search(char const *const name)
{
	found_ads = found_names = 0;
	memset(&found, 0, sizeof(found));
	bust_le_search *const s = bust_le_search_begin(heard);
	CHECK(s != NULL, "the search starts");
	if (!s) {
		return;
	}
	CHECK(until(&found_ads, 3000), "the host heard");
	if (name[0]) {
		CHECK(until(&found_names, 3000), "its name heard");
	}
	bust_le_search_end(s);
	CHECK(!strcmp(found.name, name) && !strcmp(found.id, "rc0ffee123456") && found.rssi == -47 && found.le && !found.classic,
		"the device: \"%s\", %s, %d dBm", found.name, found.id, found.rssi);
}

static char const *join_fails(void)
{
	static char why[96];
	why[0] = '\0';
	bool done = false;
	ULONGLONG const end = GetTickCount64() + 8000;
	while (!done && GetTickCount64() < end) {
		CHECK(!bust_bt_connect(&found, &done, why, (int)sizeof(why)), "a link where none should be");
		Sleep(1);
	}
	CHECK(done, "the attempt ends");
	return why;
}

int main(void)
{
	InitializeCriticalSection(&A.lock);
	A.entered = CreateEventW(NULL, FALSE, FALSE, NULL);
	static bust_winrt const fake = { r_in, r_out, r_factory, r_activate, s_make, s_free, s_text };
	bust_le_use(&fake);
	CHECK(bust_le_there(), "the interfaces are there");

	/* a host heard by its scan response's name, 13 bytes at most and no character cut */
	CHECK(bust_le_host_start("ABCDEFGHIJKL\xc3\x89Z"), "the host starts");
	search("ABCDEFGHIJKL");
	CHECK(A.psm_value == 0, "PSM reads 0: no channel (%d)", A.psm_value);
	u8 const junk[5] = { 1, 2, 3, 4, 5 };
	write_from(L"stranger", junk, 5);   /* before anyone subscribed */
	bust_link *h, *g;
	if (connect_both(&h, &g)) {
		CHECK(A.hurried == 1, "a short interval asked for");
		write_from(L"stranger", junk, 5);
		talk(h, g);
		CHECK(A.biggest == MTU - 3, "the largest chunk is the MTU's (%d)", A.biggest);
		part(g, h, true);
	}
	nothing_left("after the first connection");

	/* again in the same program, the host leaving; its name refused by the radio */
	A.refuse_name = true;
	CHECK(bust_le_host_start("PLAYER"), "the host starts again");
	search("");
	A.refuse_name = false;
	if (connect_both(&h, &g)) {
		talk(h, g);
		part(h, g, false);
	}
	nothing_left("after the second connection");

	/* the failures */
	A.far_game = false;
	CHECK(!strcmp(join_fails(), "the device does not answer"), "a device without the game");
	found.classic = true;
	CHECK(strcmp(join_fails(), "the device does not answer") != 0, "heard both ways: classic is tried once LE failed");
	found.classic = false;
	A.far_game = A.slow = true;
	bool done = false;
	char why[96];
	for (int i = 0; i < 100; i++) {
		bust_bt_connect(&found, &done, why, (int)sizeof(why));
		Sleep(1);
	}
	CHECK(!done, "a slow device is waited for");
	bust_bt_connect_cancel();
	nothing_left("after a connect given up");
	A.slow = false;

	/* a radio that cannot host: nobody comes, and the stop leaves nothing */
	A.peripheral = false;
	CHECK(bust_le_host_start("PLAYER"), "the offer's thread starts");
	Sleep(100);
	CHECK(!A.on_air && !bust_bt_host_accept(), "nothing offered without the peripheral's role");
	bust_bt_host_stop();
	A.peripheral = true;
	/* an offer stopped with no guest */
	CHECK(bust_le_host_start("PLAYER"), "the host starts");
	for (int i = 0; i < 2000 && !A.on_air; i++) {
		Sleep(1);
	}
	CHECK(A.on_air, "on the air");
	bust_bt_host_stop();
	nothing_left("after an offer stopped");
	CHECK(!A.on_air, "off the air");

	printf("%s\n", failures ? "FAILED" : "OK");
	return failures != 0;
}

#endif
